// SPDX-License-Identifier: GPL-3.0-or-later
#include "SecretStore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QStandardPaths>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincred.h>
#elif defined(__APPLE__)
#include <Security/Security.h>
#else
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QElapsedTimer>
#include <QThread>
#endif

Q_LOGGING_CATEGORY(lcSecret, "emuji.secret", QtInfoMsg)

#if !defined(_WIN32) && !defined(__APPLE__)
// The Secret Service's own type: session, parameters, value, kind of text.
struct ServiceSecret {
    QDBusObjectPath session;
    QByteArray parameters, value;
    QString type;
};
Q_DECLARE_METATYPE(ServiceSecret)
static QDBusArgument &operator<<(QDBusArgument &a, const ServiceSecret &s)
{
    a.beginStructure();
    a << s.session << s.parameters << s.value << s.type;
    a.endStructure();
    return a;
}
static const QDBusArgument &operator>>(const QDBusArgument &a, ServiceSecret &s)
{
    a.beginStructure();
    a >> s.session >> s.parameters >> s.value >> s.type;
    a.endStructure();
    return a;
}
using Attributes = QMap<QString, QString>;
#endif

namespace emuji::secret {

namespace {

// Beside the settings, never in the Emuji folder: that one is synced, copied,
// sent to other people.
QString fileOf(const QString &account)
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/emuji/secrets/")
           + QString::fromLatin1(QCryptographicHash::hash(account.toUtf8(), QCryptographicHash::Sha256).toHex().left(24));
}

bool saveFile(const QString &account, const QString &password)
{
    const QString path = fileOf(account);
    const QString dir = QFileInfo(path).absolutePath();
    QDir().mkpath(dir);
    QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QFile::remove(path);
    QFile f(path);
    // Closed to the others before there is anything in it.
    return f.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFile::ReadOwner | QFile::WriteOwner)
           && f.write(password.toUtf8()) >= 0 && f.flush();
}

#ifdef _WIN32

std::wstring target(const QString &account) { return (QStringLiteral("Emuji/") + account).toStdWString(); }

bool saveStore(const QString &account, const QString &password)
{
    std::wstring name = target(account), user = account.toStdWString();
    QByteArray blob = password.toUtf8();
    CREDENTIALW c{};
    c.Type = CRED_TYPE_GENERIC;
    c.TargetName = name.data();
    c.UserName = user.data();
    c.CredentialBlob = reinterpret_cast<LPBYTE>(blob.data());
    c.CredentialBlobSize = DWORD(blob.size());
    c.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&c, 0);
}

QString loadStore(const QString &account)
{
    PCREDENTIALW c = nullptr;
    if (!CredReadW(target(account).c_str(), CRED_TYPE_GENERIC, 0, &c))
        return {};
    const QString out = QString::fromUtf8(reinterpret_cast<const char *>(c->CredentialBlob), int(c->CredentialBlobSize));
    CredFree(c);
    return out;
}

void forgetStore(const QString &account) { CredDeleteW(target(account).c_str(), CRED_TYPE_GENERIC, 0); }

#elif defined(__APPLE__)

template<typename T>
struct Cf {
    T ref;
    ~Cf() { if (ref) CFRelease(ref); }
};

// The item of this account in the user's keychain.
CFMutableDictionaryRef itemOf(const QString &account)
{
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const Cf<CFStringRef> name{account.toCFString()};
    CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(q, kSecAttrService, CFSTR("Emuji"));
    CFDictionarySetValue(q, kSecAttrAccount, name.ref);
    return q;
}

void forgetStore(const QString &account)
{
    const Cf<CFMutableDictionaryRef> q{itemOf(account)};
    SecItemDelete(q.ref);
}

bool saveStore(const QString &account, const QString &password)
{
    // (Made again rather than changed: one that an earlier Emuji made would
    // ask the user for permission.)
    forgetStore(account);
    const Cf<CFMutableDictionaryRef> q{itemOf(account)};
    const Cf<CFDataRef> value{password.toUtf8().toCFData()};
    CFDictionarySetValue(q.ref, kSecValueData, value.ref);
    const OSStatus s = SecItemAdd(q.ref, nullptr);
    if (s != errSecSuccess)
        qCInfo(lcSecret) << "Not kept in the keychain:" << s;
    return s == errSecSuccess;
}

QString loadStore(const QString &account)
{
    const Cf<CFMutableDictionaryRef> q{itemOf(account)};
    CFDictionarySetValue(q.ref, kSecReturnData, kCFBooleanTrue);
    CFTypeRef found = nullptr;
    if (SecItemCopyMatching(q.ref, &found) != errSecSuccess)
        return {};
    const Cf<CFTypeRef> keep{found};
    return QString::fromUtf8(QByteArray::fromCFData(static_cast<CFDataRef>(found)));
}

#else

const QString kService = QStringLiteral("org.freedesktop.secrets"), kRoot = QStringLiteral("/org/freedesktop/secrets");
constexpr int kWait = 5000, kUserWait = 60000; // ms: for the service, for the user in front of it

QString iface(const char *name) { return QStringLiteral("org.freedesktop.Secret.") + QLatin1String(name); }

Attributes attributes(const QString &account)
{
    return {{QStringLiteral("application"), QStringLiteral("emuji")}, {QStringLiteral("account"), account}};
}

struct Service {
    QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("emuji-secrets"));
    QDBusObjectPath session;

    bool open()
    {
        qDBusRegisterMetaType<ServiceSecret>();
        qDBusRegisterMetaType<Attributes>();
        if (!bus.isConnected())
            return false;
        QDBusMessage r = call(kRoot, "Service", "OpenSession", {QStringLiteral("plain"), QVariant::fromValue(QDBusVariant(QString()))});
        if (r.type() != QDBusMessage::ReplyMessage || r.arguments().size() < 2)
            return false;
        session = r.arguments().at(1).value<QDBusObjectPath>();
        return true;
    }
    QDBusMessage call(const QString &path, const char *of, const char *method, const QList<QVariant> &args)
    {
        QDBusMessage m = QDBusMessage::createMethodCall(kService, path, iface(of), QLatin1String(method));
        m.setArguments(args);
        return bus.call(m, QDBus::Block, kWait);
    }
    // The user may have to type the password of the store.
    bool prompt(const QString &path)
    {
        if (path.isEmpty() || path == u"/")
            return true;
        call(path, "Prompt", "Prompt", {QString()});
        // Its answer is a signal, and this waits: look until the prompt is gone.
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < kUserWait) {
            QThread::msleep(300);
            QDBusMessage m = QDBusMessage::createMethodCall(kService, path, QStringLiteral("org.freedesktop.DBus.Introspectable"), QStringLiteral("Introspect"));
            const QDBusMessage r = bus.call(m, QDBus::Block, kWait);
            if (r.type() != QDBusMessage::ReplyMessage || !r.arguments().value(0).toString().contains(u"Secret.Prompt"))
                return true;
        }
        return false;
    }
    bool unlock(const QDBusObjectPath &what)
    {
        const QDBusMessage r = call(kRoot, "Service", "Unlock", {QVariant::fromValue(QList<QDBusObjectPath>{what})});
        return r.type() == QDBusMessage::ReplyMessage && prompt(r.arguments().value(1).value<QDBusObjectPath>().path());
    }
    QList<QDBusObjectPath> find(const QString &account)
    {
        const QDBusMessage r = call(kRoot, "Service", "SearchItems", {QVariant::fromValue(attributes(account))});
        if (r.type() != QDBusMessage::ReplyMessage || r.arguments().size() < 2)
            return {};
        QList<QDBusObjectPath> open, locked;
        r.arguments().at(0).value<QDBusArgument>() >> open;
        r.arguments().at(1).value<QDBusArgument>() >> locked;
        if (open.isEmpty() && !locked.isEmpty() && unlock(locked.first()))
            return locked;
        return open;
    }
    QString read(const QDBusObjectPath &item)
    {
        const QDBusMessage r = call(item.path(), "Item", "GetSecret", {QVariant::fromValue(session)});
        if (r.type() != QDBusMessage::ReplyMessage || r.arguments().isEmpty())
            return {};
        ServiceSecret s;
        r.arguments().at(0).value<QDBusArgument>() >> s;
        return QString::fromUtf8(s.value);
    }
};

QString loadStore(const QString &account)
{
    Service s;
    if (!s.open())
        return {};
    const auto items = s.find(account);
    return items.isEmpty() ? QString() : s.read(items.first());
}

bool saveStore(const QString &account, const QString &password)
{
    Service s;
    if (!s.open())
        return false;
    const QDBusObjectPath collection(kRoot + QStringLiteral("/aliases/default"));
    if (!s.unlock(collection))
        return false;
    const QVariantMap properties{{iface("Item.Label"), QStringLiteral("Emuji: ") + account},
                                 {iface("Item.Attributes"), QVariant::fromValue(attributes(account))}};
    const QDBusMessage r = s.call(collection.path(), "Collection", "CreateItem",
                                  {properties, QVariant::fromValue(ServiceSecret{s.session, {}, password.toUtf8(), QStringLiteral("text/plain; charset=utf8")}), true});
    if (r.type() != QDBusMessage::ReplyMessage) {
        qCInfo(lcSecret) << "Not kept in the system's password store:" << r.errorMessage();
        return false;
    }
    return s.prompt(r.arguments().value(1).value<QDBusObjectPath>().path()) && loadStore(account) == password;
}

void forgetStore(const QString &account)
{
    Service s;
    if (!s.open())
        return;
    for (const QDBusObjectPath &item : s.find(account))
        s.call(item.path(), "Item", "Delete", {});
}

#endif

} // namespace

bool storeThere()
{
#if defined(_WIN32) || defined(__APPLE__)
    return true;
#else
    Service s;
    return s.open();
#endif
}

Where save(const QString &account, const QString &password, bool inFile)
{
    if (saveStore(account, password)) {
        QFile::remove(fileOf(account));
        return Where::Store;
    }
    if (!inFile)
        return Where::None;
    qCInfo(lcSecret) << "No password store here: a file that only this user can read";
    return saveFile(account, password) ? Where::File : Where::None;
}

QString load(const QString &account, Where *where)
{
    if (where)
        *where = Where::None;
    QFile f(fileOf(account));
    if (f.open(QIODevice::ReadOnly)) {
        if (where)
            *where = Where::File;
        return QString::fromUtf8(f.readAll());
    }
    const QString out = loadStore(account);
    if (where && !out.isEmpty())
        *where = Where::Store;
    return out;
}

void forget(const QString &account)
{
    QFile::remove(fileOf(account));
    forgetStore(account);
}

} // namespace emuji::secret
