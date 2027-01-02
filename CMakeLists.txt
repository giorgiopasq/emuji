# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.21)

project(emuji VERSION 0.43.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

include(GNUInstallDirs)

# Checks memory and undefined behaviour while running: for the tests, slow.
option(EMUJI_SANITIZE "Build with the address and undefined-behaviour sanitizers" OFF)
if(EMUJI_SANITIZE)
    add_compile_options(-g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined)
    add_link_options(-fsanitize=address,undefined)
endif()

# Hardening, the same whatever the distribution's compiler does by default.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
    add_compile_options(-fstack-protector-strong)
    if(NOT WIN32)
        # For the linker too: without this check CMake passes -fPIE but not
        # -pie, which Ubuntu's compiler adds by itself and Fedora's doesn't.
        include(CheckPIESupported)
        check_pie_supported(LANGUAGES C CXX)
        set(CMAKE_POSITION_INDEPENDENT_CODE ON)
        if(NOT APPLE) # (macOS does both by itself)
            add_link_options(-Wl,-z,relro,-z,now)
        endif()
        if(NOT EMUJI_SANITIZE) # needs optimised code: not in Debug
            add_compile_options("$<$<CONFIG:Release,RelWithDebInfo>:-U_FORTIFY_SOURCE;-D_FORTIFY_SOURCE=3>")
        endif()
    endif()
endif()

# Qt 6.4 is the floor (Ubuntu 24.04); newer Qt from KDE/TUXEDO repos is fine.
find_package(ZLIB REQUIRED)
# Hardware-rendered cores (PSP, PS2, PS3) draw through a headless EGL context
# on Linux, a hidden window's WGL context on Windows, a CGL one on macOS.
if(NOT WIN32 AND NOT APPLE)
    find_package(OpenGL REQUIRED COMPONENTS EGL)
endif()
if(APPLE)
    # Vulkan on a Mac is MoltenVK: its headers, and the library itself for
    # what runs from the build folder (packaging/macos/deps.sh has both).
    set(EMUJI_MOLTENVK_DIR "" CACHE PATH "The folder of libMoltenVK.dylib, with its headers in ../include")
    if(EMUJI_MOLTENVK_DIR)
        include_directories(SYSTEM ${EMUJI_MOLTENVK_DIR}/../include)
    endif()
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(SOUNDTOUCH REQUIRED IMPORTED_TARGET soundtouch)
pkg_check_modules(ARCHIVE REQUIRED IMPORTED_TARGET libarchive) # Add games: .zip, .7z, .rar
# .chd discs (identification only). Packaged on Ubuntu; elsewhere (Windows)
# built from its source, statically.
pkg_check_modules(CHDR IMPORTED_TARGET libchdr)
if(CHDR_FOUND)
    set(EMUJI_CHDR_TARGET PkgConfig::CHDR)
else()
    include(FetchContent)
    set(BUILD_SHARED_LIBS OFF)
    set(INSTALL_STATIC_LIBS OFF CACHE BOOL "" FORCE)
    set(WITH_SYSTEM_ZLIB ON CACHE BOOL "" FORCE)
    FetchContent_Declare(libchdr
        GIT_REPOSITORY https://github.com/rtissera/libchdr.git
        GIT_TAG 72db197125ab29f1ef3bec4066884ec0e10851c8
        GIT_SHALLOW FALSE)
    FetchContent_MakeAvailable(libchdr)
    set(EMUJI_CHDR_TARGET chdr-static)
endif()
# Platform.cpp (in the app and in the tests) asks Windows for 1 ms timers.
if(WIN32)
    link_libraries(winmm)
endif()
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Qml Quick QuickControls2 LinguistTools Network ShaderTools)
qt_standard_project_setup()

# SDL3 is not packaged on Ubuntu 24.04: by default it is fetched and linked
# statically, so the .deb has no dependency the distro cannot satisfy.
option(EMUJI_SYSTEM_SDL3 "Use the system SDL3 instead of the bundled one" OFF)
if(EMUJI_SYSTEM_SDL3)
    find_package(SDL3 REQUIRED CONFIG)
    set(EMUJI_SDL_TARGET SDL3::SDL3)
else()
    find_package(SDL3 CONFIG QUIET)
    if(SDL3_FOUND AND TARGET SDL3::SDL3-static)
        set(EMUJI_SDL_TARGET SDL3::SDL3-static)
    else()
        include(FetchContent)
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
        set(SDL_STATIC_PIC ON CACHE BOOL "" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        set(SDL_TESTS OFF CACHE BOOL "" FORCE)
        set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(SDL3
            GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
            GIT_TAG a8589a84226a6202831a3d49ff4edda4acab9acd) # release-3.2.24, by commit
        FetchContent_MakeAvailable(SDL3)
        set(EMUJI_SDL_TARGET SDL3::SDL3-static)
    endif()
endif()

# The library: scan, names, order, covers (the app and its tests).
set(EMUJI_LIBRARY_SOURCES
    src/library/LibraryModel.cpp
    src/library/LibraryEntry.cpp
    src/library/LibraryScanner.cpp
    src/core/StateFile.cpp
    src/library/DiscGroups.cpp
    src/library/GameRemoval.cpp
    src/library/UserNames.cpp
    src/library/NaturalSort.cpp
    src/library/GameIdentity.cpp
    src/library/CoverFetcher.cpp
    src/library/covers/CoverDatabase.cpp
    src/library/covers/CoverMatcher.cpp
    src/library/covers/GameArt.cpp)

# Export, import, previous versions and sync of the saves (the app and its tests).
set(EMUJI_SAVES_SOURCES
    src/saves/SaveSets.cpp
    src/saves/WebDav.cpp
    src/saves/SyncEngine.cpp
    src/saves/SecretStore.cpp)

# "Add games" (the app and its tests).
set(EMUJI_IMPORT_SOURCES
    src/library/GameImporter.cpp
    src/library/import/ArchiveExtractor.cpp
    src/library/import/BiosImporter.cpp
    src/library/import/GameDetector.cpp
    src/library/import/GamePlacer.cpp
    src/library/import/ImportTransaction.cpp)

if(WIN32)
    set(EMUJI_HW_RENDERER src/core/HwRendererWindows.cpp)
elseif(APPLE)
    set(EMUJI_HW_RENDERER src/core/HwRendererMac.cpp)
else()
    set(EMUJI_HW_RENDERER src/core/HwRendererLinux.cpp)
endif()

qt_add_executable(emuji
    src/main.cpp
    src/core/LibretroCore.cpp src/core/LibretroCore.h
    src/core/HwRenderer.cpp src/core/HwRenderer.h src/core/HwGl.h
    ${EMUJI_HW_RENDERER}
    src/core/VkRenderer.cpp src/core/VkRenderer.h
    src/core/Platform.cpp src/core/Platform.h src/core/SavesLock.cpp src/core/SavesLock.h
    src/core/IpcPlatform.cpp third_party/libretro/libretro_vulkan.h
    src/core/Emulator.cpp src/core/Emulator.h
    src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/SystemCatalog.h
    src/core/DiscImage.cpp src/core/DiscImage.h
    src/core/ResumeManifest.cpp src/core/ResumeManifest.h
    src/core/StateFile.cpp src/core/StateFile.h
    src/core/CoreTags.cpp src/core/OldCores.cpp src/core/CoreTags.h
    src/core/SaveFiles.cpp src/core/SaveFiles.h src/core/WriteWhole.h
    src/core/ResumableDownload.cpp src/core/ResumableDownload.h
    src/core/Background.cpp src/core/Background.h
    src/core/CoreDownloader.cpp src/core/CoreDownloader.h
    src/core/ZipReader.cpp src/core/ZipReader.h
    src/core/CoreHost.cpp src/core/CoreHost.h src/core/Ipc.h
    src/audio/AudioOutput.cpp src/audio/AudioOutput.h
    src/input/InputManager.cpp src/input/PadButtons.cpp src/input/InputManager.h
    src/input/GamepadNavigator.cpp src/input/GamepadNavigator.h src/input/PadNavigation.h
    src/ui/GameView.cpp src/ui/GameView.h
    src/app/Settings.cpp src/app/Settings.h
    src/app/BugReport.cpp src/app/BugReport.h
    src/app/FolderPicker.cpp src/app/FolderPicker.h
    src/app/FolderMover.cpp src/app/FolderMover.h
    src/app/SingleInstance.cpp src/app/SingleInstance.h
    src/app/UpdateNotice.cpp src/app/UpdateNotice.h
    src/app/AltTapFilter.cpp src/app/AltTapFilter.h
    ${EMUJI_LIBRARY_SOURCES} src/library/LibraryModel.h
    src/library/CoverImageProvider.cpp src/library/CoverImageProvider.h
    src/library/CoverFetcher.h
    src/library/SbiFetcher.cpp src/library/SbiFetcher.h
    ${EMUJI_IMPORT_SOURCES} src/library/GameImporter.h
    src/library/GameIdentity.h
    ${EMUJI_SAVES_SOURCES} src/saves/SaveKeeper.cpp src/saves/SaveKeeper.h
    src/library/SaveStatesModel.cpp src/library/SaveStatesModel.h
    src/library/LibraryFilter.cpp src/library/LibraryFilter.h src/library/NaturalSort.h
)

# Shaders for the picture (compiled to .qsb, every graphics API Qt supports).
qt_add_shaders(emuji "emuji_shaders"
    PREFIX /emuji
    FILES shaders/drawn.frag shaders/screen.frag
)

target_compile_definitions(emuji PRIVATE EMUJI_VERSION="${PROJECT_VERSION}")
target_include_directories(emuji PRIVATE src src/core src/ui src/app src/library src/saves src/input third_party/libretro third_party/khronos)
target_compile_options(emuji PRIVATE -Wall -Wextra -Wno-unused-parameter)

set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(emuji
    URI Emuji
    VERSION 1.0
    QML_FILES qml/Main.qml qml/Onboarding.qml qml/LibraryPage.qml qml/ControlsDialog.qml qml/SaveStatesDialog.qml qml/Theme.qml qml/GameCard.qml qml/SearchField.qml qml/PillButton.qml qml/SettingRow.qml qml/SettingsPage.qml qml/ResumeDialog.qml qml/BiosDialog.qml qml/SupportPage.qml qml/ReportDialog.qml qml/VersionsDialog.qml qml/ChoiceDialog.qml qml/FolderChooser.qml
    RESOURCE_PREFIX /
)

# QML is compiled to bytecode, not also to C++: that code calls private Qt
# functions, which would tie each package to one Qt release (an update from
# 6.12 to 6.13 could not install). With another Qt, the bytecode is made again
# at the first start.
set_target_properties(emuji PROPERTIES QT_QMLCACHEGEN_ARGUMENTS "--only-bytecode")

# UI translations. English is the source language.
# Update the .ts files with: cmake --build build --target update_translations
qt_add_translations(emuji
    TS_FILES i18n/emuji_it.ts i18n/emuji_fr.ts i18n/emuji_de.ts i18n/emuji_es.ts
    RESOURCE_PREFIX /i18n
    LUPDATE_OPTIONS -no-obsolete
)

qt_add_resources(emuji "emuji_data"
    PREFIX /emuji
    FILES data/fonts/Outfit-Medium.ttf data/fonts/Outfit-SemiBold.ttf data/fonts/Outfit-Bold.ttf data/systems.json data/cover-fixes.json data/series.json data/icons/io.github.emuji.Emuji-256.png data/icons/io.github.emuji.Emuji.svg
        data/icons/systems/library.svg data/icons/systems/recent.svg data/icons/systems/gb.svg data/icons/systems/gbc.svg data/icons/systems/gba.svg data/icons/systems/nes.svg data/icons/systems/snes.svg data/icons/systems/nds.svg data/icons/systems/3ds.svg data/icons/systems/psx.svg data/icons/systems/psp.svg data/icons/systems/ps2.svg data/icons/systems/ps3.svg data/icons/systems/psvita.svg data/icons/systems/n64.svg data/icons/systems/gc.svg data/icons/systems/wii.svg data/icons/systems/default.svg
        data/icons/systems/refresh.svg data/icons/systems/saves.svg data/icons/systems/sync.svg data/icons/systems/folder.svg data/icons/systems/settings.svg data/icons/systems/sun.svg data/icons/systems/quit.svg data/icons/systems/accessibility.svg data/icons/systems/moon.svg
        data/icons/systems/general.svg data/icons/systems/keyboard.svg data/icons/systems/info.svg data/icons/systems/report.svg data/icons/systems/support.svg data/icons/systems/donate.svg data/icons/systems/tip.svg
        data/icons/systems-dark/library.svg data/icons/systems-dark/recent.svg data/icons/systems-dark/gb.svg data/icons/systems-dark/gbc.svg data/icons/systems-dark/gba.svg data/icons/systems-dark/nes.svg data/icons/systems-dark/snes.svg data/icons/systems-dark/nds.svg data/icons/systems-dark/3ds.svg data/icons/systems-dark/psx.svg data/icons/systems-dark/psp.svg data/icons/systems-dark/ps2.svg data/icons/systems-dark/ps3.svg data/icons/systems-dark/psvita.svg data/icons/systems-dark/n64.svg data/icons/systems-dark/gc.svg data/icons/systems-dark/wii.svg data/icons/systems-dark/default.svg data/icons/systems-dark/refresh.svg data/icons/systems-dark/saves.svg data/icons/systems-dark/sync.svg data/icons/systems-dark/folder.svg data/icons/systems-dark/settings.svg data/icons/systems-dark/sun.svg data/icons/systems-dark/quit.svg data/icons/systems-dark/accessibility.svg data/icons/systems-dark/moon.svg
        data/icons/systems-dark/general.svg data/icons/systems-dark/keyboard.svg data/icons/systems-dark/info.svg data/icons/systems-dark/report.svg data/icons/systems-dark/support.svg data/icons/systems-dark/donate.svg data/icons/systems-dark/tip.svg
)

target_link_libraries(emuji PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Network
    ZLIB::ZLIB
    ${EMUJI_CHDR_TARGET}
    PkgConfig::ARCHIVE
    PkgConfig::SOUNDTOUCH
    ${EMUJI_SDL_TARGET}
    ${CMAKE_DL_LIBS}
)
if(WIN32)
    # WGL (opengl32: the context; gdi32: the pixel format). A window app: no console.
    target_link_libraries(emuji PRIVATE opengl32 gdi32 winmm) # winmm: timeBeginPeriod
    set_target_properties(emuji PROPERTIES WIN32_EXECUTABLE TRUE)
    target_sources(emuji PRIVATE packaging/windows/emuji.rc)
    install(TARGETS emuji RUNTIME DESTINATION .)
elseif(APPLE)
    # Emuji.app: Qt and the rest go in with packaging/macos/package.sh.
    target_link_libraries(emuji PRIVATE "-framework OpenGL")
    set(MACOSX_BUNDLE_ICON_FILE emuji.icns)
    set_source_files_properties(packaging/macos/emuji.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(emuji PRIVATE packaging/macos/emuji.icns)
    set_target_properties(emuji PROPERTIES OUTPUT_NAME Emuji MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in
        BUILD_RPATH "${EMUJI_MOLTENVK_DIR};@executable_path/../Frameworks"
        BUILD_WITH_INSTALL_RPATH OFF)
else()
    target_link_libraries(emuji PRIVATE OpenGL::EGL)
endif()

if(NOT WIN32 AND NOT APPLE) # --- Linux: install layout, .deb and .rpm ------------------------------
install(TARGETS emuji RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/io.github.emuji.Emuji.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/icons/io.github.emuji.Emuji.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES data/icons/io.github.emuji.Emuji-256.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps
        RENAME io.github.emuji.Emuji.png)
# Our .deb and .rpm say their package's name too: without it Discover and
# GNOME Software don't know what to remove. (A Flatpak has none.)
file(READ packaging/io.github.emuji.Emuji.metainfo.xml EMUJI_METAINFO)
if(NOT CMAKE_INSTALL_PREFIX STREQUAL "/app")
    string(REPLACE "  <launchable" "  <pkgname>emuji</pkgname>\n  <launchable" EMUJI_METAINFO "${EMUJI_METAINFO}")
endif()
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/metainfo/io.github.emuji.Emuji.metainfo.xml "${EMUJI_METAINFO}")
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/metainfo/io.github.emuji.Emuji.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)

# --- .deb package (cpack -G DEB) -------------------------------------------
set(CPACK_PACKAGE_NAME "emuji")
set(CPACK_PACKAGE_VENDOR "Emuji")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Desktop-first emulation frontend for Linux")
set(CPACK_PACKAGE_CONTACT "Emuji <noreply@localhost>")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION "games")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
# (Debian 13 has the SVG plugins, that is the icons, in a package of their own.)
set(CPACK_DEBIAN_PACKAGE_DEPENDS
    "qml6-module-qtquick, qml6-module-qtquick-dialogs, qml6-module-qt5compat-graphicaleffects, libqt6svg6, qt6-svg-plugins | libqt6svg6 (<< 6.7.2-5~), qt6-image-formats-plugins, qml6-module-qtcore, qml6-module-qtquick-controls, qml6-module-qtquick-layouts, qml6-module-qtquick-window, qml6-module-qtquick-templates, qml6-module-qtqml-workerscript")
# Emuji is itself a libretro frontend: distribution core packages
# (libretro-*) depend on "retroarch | libretro-frontend", so without this
# line apt would pull RetroArch in. No core is recommended: missing cores are
# downloaded, current, on first use.
set(CPACK_DEBIAN_PACKAGE_PROVIDES "libretro-frontend")
set(CPACK_DEBIAN_PACKAGE_SUGGESTS "qml6-module-org-kde-desktop, qt6-translations-l10n")

# --- .rpm package (cpack -G RPM), built on Fedora ----------------------------
# Library dependencies come from rpm's automatic scan; the QML modules and
# the SVG plugin, loaded at run time, are listed by hand: the names are the
# distribution's (-DEMUJI_RPM_DISTRO=opensuse, built there).
set(EMUJI_RPM_DISTRO "fedora" CACHE STRING "The distribution the .rpm is for: fedora or opensuse")
set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-or-later")
set(CPACK_RPM_PACKAGE_GROUP "Amusements/Games")
set(CPACK_RPM_PACKAGE_URL "https://github.com/giorgiopasq/emuji")
set(CPACK_RPM_PACKAGE_DESCRIPTION "Emuji plays your Nintendo and Sony games on the desktop with nothing to set up: it recognises games, downloads the emulators it needs and their box art.")
if(EMUJI_RPM_DISTRO STREQUAL "opensuse")
    set(CPACK_RPM_FILE_NAME "emuji-${PROJECT_VERSION}-1.opensuse.${CMAKE_SYSTEM_PROCESSOR}.rpm")
    set(CPACK_RPM_PACKAGE_REQUIRES "qt6-declarative-imports, qt6-qt5compat-imports, libQt6Svg6, qt6-imageformats")
else()
    # emuji.org looks for this very name: see CONTRIBUTING.md.
    set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
    set(CPACK_RPM_PACKAGE_REQUIRES "qt6-qtdeclarative, qt6-qt5compat, qt6-qtsvg, qt6-qtimageformats")
endif()
set(CPACK_RPM_PACKAGE_PROVIDES "libretro-frontend")
set(CPACK_RPM_PACKAGE_AUTOREQ ON)
# Folders that belong to the filesystem package, not to Emuji.
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
    /usr/share/applications /usr/share/icons /usr/share/icons/hicolor
    /usr/share/icons/hicolor/scalable /usr/share/icons/hicolor/scalable/apps
    /usr/share/icons/hicolor/256x256 /usr/share/icons/hicolor/256x256/apps /usr/share/metainfo)
include(CPack)
endif()

# The password of the sync server: Secret Service, or the store of Windows or macOS.
if(WIN32)
    set(EMUJI_SECRET_LIBS advapi32)
elseif(APPLE)
    set(EMUJI_SECRET_LIBS "-framework Security" "-framework CoreFoundation")
else()
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    set(EMUJI_SECRET_LIBS Qt6::DBus)
endif()
target_link_libraries(emuji PRIVATE ${EMUJI_SECRET_LIBS})

# --- tests (not installed) ---------------------------------------------------
add_executable(audio_stretch_test EXCLUDE_FROM_ALL tests/audio_stretch_test.cpp src/audio/AudioOutput.cpp)
target_include_directories(audio_stretch_test PRIVATE src)
target_link_libraries(audio_stretch_test PRIVATE Qt6::Core ${EMUJI_SDL_TARGET} PkgConfig::SOUNDTOUCH)
add_executable(library_cover_test EXCLUDE_FROM_ALL tests/library_cover_test.cpp
    ${EMUJI_LIBRARY_SOURCES} src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp src/core/Background.cpp)
target_include_directories(library_cover_test PRIVATE src)
target_link_libraries(library_cover_test PRIVATE Qt6::Core Qt6::Gui Qt6::Network ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE)
qt_add_resources(library_cover_test "library_cover_test_data" PREFIX /emuji FILES data/systems.json)
add_executable(vsync_test EXCLUDE_FROM_ALL tests/vsync_test.cpp src/core/Emulator.cpp src/core/CoreTags.cpp src/core/OldCores.cpp src/core/Background.cpp src/core/IpcPlatform.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp src/core/ResumeManifest.cpp src/core/StateFile.cpp src/input/InputManager.cpp src/input/PadButtons.cpp)
target_include_directories(vsync_test PRIVATE src src/core third_party/libretro)
target_link_libraries(vsync_test PRIVATE Qt6::Core Qt6::Gui Qt6::Qml ${EMUJI_SDL_TARGET} ZLIB::ZLIB ${EMUJI_CHDR_TARGET})
qt_add_resources(vsync_test "vsync_test_data" PREFIX /emuji FILES data/systems.json)
add_executable(vita_art_test EXCLUDE_FROM_ALL tests/vita_art_test.cpp
    ${EMUJI_LIBRARY_SOURCES} src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp src/core/Background.cpp)
target_include_directories(vita_art_test PRIVATE src)
target_link_libraries(vita_art_test PRIVATE Qt6::Core Qt6::Gui Qt6::Network ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE)
qt_add_resources(vita_art_test "vita_art_test_data" PREFIX /emuji FILES data/systems.json)
add_executable(cover_trim_test EXCLUDE_FROM_ALL tests/cover_trim_test.cpp src/library/CoverImageProvider.cpp)
target_include_directories(cover_trim_test PRIVATE src)
target_link_libraries(cover_trim_test PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick)
add_executable(bug_report_test EXCLUDE_FROM_ALL tests/bug_report_test.cpp src/app/BugReport.cpp src/app/Settings.cpp
    src/core/VkRenderer.cpp src/core/Platform.cpp src/core/SavesLock.cpp ${EMUJI_LIBRARY_SOURCES} src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Background.cpp)
target_include_directories(bug_report_test PRIVATE src src/core third_party/libretro)
target_link_libraries(bug_report_test PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Network ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE)
qt_add_resources(bug_report_test "bug_report_test_data" PREFIX /emuji FILES data/systems.json)
# Its window too, by itself.
set_source_files_properties(tests/report_window.qmldir PROPERTIES QT_RESOURCE_ALIAS qmldir)
qt_add_resources(bug_report_test "bug_report_test_window" PREFIX /window/Emuji BASE qml
    FILES qml/Theme.qml qml/PillButton.qml qml/ReportDialog.qml)
qt_add_resources(bug_report_test "bug_report_test_qmldir" PREFIX /window/Emuji FILES tests/report_window.qmldir)
add_executable(update_notice_test EXCLUDE_FROM_ALL tests/update_notice_test.cpp src/app/UpdateNotice.cpp src/app/UpdateNotice.h
    src/app/Settings.cpp src/app/Settings.h src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp)
target_include_directories(update_notice_test PRIVATE src src/core third_party/libretro)
target_link_libraries(update_notice_test PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Network ZLIB::ZLIB ${EMUJI_CHDR_TARGET})
add_executable(saves_lock_test EXCLUDE_FROM_ALL tests/saves_lock_test.cpp src/core/SavesLock.cpp)
target_include_directories(saves_lock_test PRIVATE src)
target_link_libraries(saves_lock_test PRIVATE Qt6::Core)
add_executable(remove_test EXCLUDE_FROM_ALL tests/remove_test.cpp
    ${EMUJI_LIBRARY_SOURCES} src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp src/core/Background.cpp)
target_include_directories(remove_test PRIVATE src)
target_link_libraries(remove_test PRIVATE Qt6::Core Qt6::Gui Qt6::Network ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE)
qt_add_resources(remove_test "remove_test_data" PREFIX /emuji FILES data/systems.json data/series.json)
add_executable(rename_test EXCLUDE_FROM_ALL tests/rename_test.cpp
    ${EMUJI_LIBRARY_SOURCES} src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp src/core/Background.cpp)
target_include_directories(rename_test PRIVATE src)
target_link_libraries(rename_test PRIVATE Qt6::Core Qt6::Gui Qt6::Network ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE)
qt_add_resources(rename_test "rename_test_data" PREFIX /emuji FILES data/systems.json)
add_executable(collision_test EXCLUDE_FROM_ALL tests/collision_test.cpp
    ${EMUJI_LIBRARY_SOURCES} src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp src/core/Background.cpp)
target_include_directories(collision_test PRIVATE src)
target_link_libraries(collision_test PRIVATE Qt6::Core Qt6::Gui Qt6::Network ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE)
qt_add_resources(collision_test "collision_test_data" PREFIX /emuji FILES data/systems.json)
add_executable(library_test EXCLUDE_FROM_ALL tests/library_test.cpp
    ${EMUJI_LIBRARY_SOURCES} src/library/SaveStatesModel.cpp src/core/ResumeManifest.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp src/core/Background.cpp)
target_include_directories(library_test PRIVATE src)
target_link_libraries(library_test PRIVATE Qt6::Core Qt6::Gui Qt6::Network ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE)
qt_add_resources(library_test "library_test_data" PREFIX /emuji FILES data/systems.json)
add_executable(disc_test EXCLUDE_FROM_ALL tests/disc_test.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp)
target_include_directories(disc_test PRIVATE src)
target_link_libraries(disc_test PRIVATE Qt6::Core ZLIB::ZLIB ${EMUJI_CHDR_TARGET})
qt_add_resources(disc_test "disc_test_data" PREFIX /emuji FILES data/systems.json)
add_executable(disc_limits_test EXCLUDE_FROM_ALL tests/disc_limits_test.cpp src/core/DiscImage.cpp src/core/ResumeManifest.cpp src/core/StateFile.cpp)
target_include_directories(disc_limits_test PRIVATE src)
target_link_libraries(disc_limits_test PRIVATE Qt6::Core ZLIB::ZLIB ${EMUJI_CHDR_TARGET})

# The consoles' screens, measured (Linux: needs Xvfb).
add_executable(screen_test EXCLUDE_FROM_ALL tests/screen_test.cpp)
target_link_libraries(screen_test PRIVATE Qt6::Core Qt6::Gui Qt6::Quick)
qt_add_shaders(screen_test "screen_test_shaders" PREFIX /emuji FILES shaders/screen.frag shaders/drawn.frag)

# The interface font is built into the binary: its licence goes with it.
install(FILES third_party/fidelityfx/LICENSE.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/emuji RENAME MIT-FidelityFX.txt)
install(FILES data/fonts/OFL.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/emuji RENAME OFL-Outfit.txt)

# import_test <games dir> <file...>: the "Add games" work without the window.
add_executable(import_test EXCLUDE_FROM_ALL tests/import_test.cpp
    ${EMUJI_IMPORT_SOURCES} src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp src/core/Background.cpp)
target_include_directories(import_test PRIVATE src)
target_link_libraries(import_test PRIVATE Qt6::Core ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE)
qt_add_resources(import_test "import_test_data" PREFIX /emuji FILES data/systems.json)

# importer_check: automatic checks of "Add games" (ctest, CI).
add_executable(importer_check EXCLUDE_FROM_ALL tests/importer_check.cpp
    ${EMUJI_IMPORT_SOURCES} src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp src/core/Background.cpp)
target_include_directories(importer_check PRIVATE src)
target_link_libraries(importer_check PRIVATE Qt6::Core ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE)
qt_add_resources(importer_check "importer_check_data" PREFIX /emuji FILES data/systems.json)

# A crash leaves its line in the log (Windows and Linux); resume points
# say which emulator made them.
add_executable(crash_log_test EXCLUDE_FROM_ALL tests/crash_log_test.cpp src/core/Platform.cpp src/core/SavesLock.cpp src/core/ResumeManifest.cpp src/core/StateFile.cpp)
target_include_directories(crash_log_test PRIVATE src)
target_link_libraries(crash_log_test PRIVATE Qt6::Core ZLIB::ZLIB)

# Saves: written whole or not at all, never lost to another emulator or
# another game's rename. On Linux also with a real core host and a fake core.
add_executable(saves_test EXCLUDE_FROM_ALL tests/saves_test.cpp src/core/SaveFiles.cpp src/core/ResumeManifest.cpp src/core/StateFile.cpp
    src/core/Emulator.cpp src/core/CoreTags.cpp src/core/OldCores.cpp src/core/Background.cpp src/core/IpcPlatform.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp
    src/input/InputManager.cpp src/input/PadButtons.cpp src/library/GameIdentity.cpp)
target_include_directories(saves_test PRIVATE src src/core third_party/libretro)
target_link_libraries(saves_test PRIVATE Qt6::Core Qt6::Gui Qt6::Qml ${EMUJI_SDL_TARGET} ZLIB::ZLIB ${EMUJI_CHDR_TARGET})
qt_add_resources(saves_test "saves_test_data" PREFIX /emuji FILES data/systems.json)
# An update that fails doesn't stop the game.
add_executable(core_update_test EXCLUDE_FROM_ALL tests/core_update_test.cpp src/core/OldCores.cpp src/core/Background.cpp src/core/CoreTags.cpp src/core/ResumeManifest.cpp src/core/StateFile.cpp src/core/CoreDownloader.cpp src/core/CoreDownloader.h
    src/core/ResumableDownload.cpp src/core/ResumableDownload.h src/core/ZipReader.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp
    src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp)
target_include_directories(core_update_test PRIVATE src src/core)
target_link_libraries(core_update_test PRIVATE Qt6::Core Qt6::Qml Qt6::Network ZLIB::ZLIB ${EMUJI_CHDR_TARGET})
qt_add_resources(core_update_test "core_update_test_data" PREFIX /emuji FILES data/systems.json)
# The same from the outside: speed, keys, resume points.
add_executable(host_test EXCLUDE_FROM_ALL tests/host_test.cpp src/core/SaveFiles.cpp src/core/ResumeManifest.cpp src/core/StateFile.cpp
    src/core/Emulator.cpp src/core/CoreTags.cpp src/core/OldCores.cpp src/core/Background.cpp src/core/IpcPlatform.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp
    src/input/InputManager.cpp src/input/PadButtons.cpp src/library/GameIdentity.cpp)
target_include_directories(host_test PRIVATE src src/core third_party/libretro)
target_link_libraries(host_test PRIVATE Qt6::Core Qt6::Gui Qt6::Qml ${EMUJI_SDL_TARGET} ZLIB::ZLIB ${EMUJI_CHDR_TARGET})
qt_add_resources(host_test "host_test_data" PREFIX /emuji FILES data/systems.json)

# The consoles' system software: the known version, wherever Sony has it.
add_executable(firmware_test EXCLUDE_FROM_ALL tests/firmware_test.cpp src/core/OldCores.cpp src/core/Background.cpp src/core/CoreTags.cpp src/core/ResumeManifest.cpp src/core/StateFile.cpp src/core/CoreDownloader.cpp src/core/CoreDownloader.h
    src/core/ResumableDownload.cpp src/core/ResumableDownload.h src/core/ZipReader.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp
    src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp)
target_include_directories(firmware_test PRIVATE src src/core)
target_link_libraries(firmware_test PRIVATE Qt6::Core Qt6::Qml Qt6::Network ZLIB::ZLIB ${EMUJI_CHDR_TARGET})
set_source_files_properties(tests/data/firmware-systems.json PROPERTIES QT_RESOURCE_ALIAS data/systems.json)
qt_add_resources(firmware_test "firmware_test_data" PREFIX /emuji FILES tests/data/firmware-systems.json)

# The game's picture in a window that changes size.
add_executable(view_test EXCLUDE_FROM_ALL tests/view_test.cpp src/ui/GameView.cpp src/ui/GameView.h
    src/core/SaveFiles.cpp src/core/ResumeManifest.cpp src/core/StateFile.cpp
    src/core/Emulator.cpp src/core/CoreTags.cpp src/core/OldCores.cpp src/core/Background.cpp src/core/IpcPlatform.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp
    src/input/InputManager.cpp src/input/PadButtons.cpp src/library/GameIdentity.cpp)
target_include_directories(view_test PRIVATE src src/core src/ui third_party/libretro)
target_link_libraries(view_test PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick ${EMUJI_SDL_TARGET} ZLIB::ZLIB ${EMUJI_CHDR_TARGET})
qt_add_resources(view_test "view_test_data" PREFIX /emuji FILES data/systems.json)

# Emuji started twice, and closed from outside (Linux: signals, /proc).
if (NOT WIN32 AND NOT APPLE)
    add_executable(instance_test EXCLUDE_FROM_ALL tests/instance_test.cpp)
    target_link_libraries(instance_test PRIVATE Qt6::Core)
endif()

# Windows: the program is Emuji.exe (on Linux the command stays "emuji").
if (WIN32)
    set_target_properties(emuji PROPERTIES OUTPUT_NAME Emuji)
endif()

# The zip reader of downloaded emulators: its limits (Windows and Linux).
add_executable(zip_limits_test EXCLUDE_FROM_ALL tests/zip_limits_test.cpp src/core/ZipReader.cpp)
target_include_directories(zip_limits_test PRIVATE src)
target_link_libraries(zip_limits_test PRIVATE Qt6::Core ZLIB::ZLIB)

# Downloads that survive dropped connections (Windows and Linux).
add_executable(resumable_download_test EXCLUDE_FROM_ALL tests/resumable_download_test.cpp src/core/ResumableDownload.cpp)
target_include_directories(resumable_download_test PRIVATE src)
target_link_libraries(resumable_download_test PRIVATE Qt6::Core Qt6::Network)

# Saves as sets: exported, imported, brought back, synced with a server.
add_executable(save_sets_test EXCLUDE_FROM_ALL tests/save_sets_test.cpp
    ${EMUJI_SAVES_SOURCES} src/saves/SaveKeeper.cpp src/saves/SaveKeeper.h src/core/Background.cpp
    src/library/GameIdentity.cpp src/library/UserNames.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp)
target_include_directories(save_sets_test PRIVATE src)
target_link_libraries(save_sets_test PRIVATE Qt6::Core Qt6::Network Qt6::Qml ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE ${EMUJI_SECRET_LIBS})
qt_add_resources(save_sets_test "save_sets_test_data" PREFIX /emuji FILES data/systems.json)
# The same against a real server, at an address given to it (not in ctest).
add_executable(webdav_live_test EXCLUDE_FROM_ALL tests/webdav_live_test.cpp
    ${EMUJI_SAVES_SOURCES} src/core/Background.cpp
    src/library/GameIdentity.cpp src/library/UserNames.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp)
target_include_directories(webdav_live_test PRIVATE src)
target_link_libraries(webdav_live_test PRIVATE Qt6::Core Qt6::Network Qt6::Qml ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE ${EMUJI_SECRET_LIBS})
qt_add_resources(webdav_live_test "webdav_live_test_data" PREFIX /emuji FILES data/systems.json)

# How sharp the picture is drawn: by the screen, the card and how it went.
add_executable(picture_test EXCLUDE_FROM_ALL tests/picture_test.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp)
target_include_directories(picture_test PRIVATE src)
target_link_libraries(picture_test PRIVATE Qt6::Core ZLIB::ZLIB ${EMUJI_CHDR_TARGET})
qt_add_resources(picture_test "picture_test_data" PREFIX /emuji FILES data/systems.json)

# Moving the Emuji folder: emulators' remembered paths reset (Windows and Linux).
add_executable(folder_move_test EXCLUDE_FROM_ALL tests/folder_move_test.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp
    src/core/Platform.cpp src/core/SavesLock.cpp src/core/DiscImage.cpp)
target_include_directories(folder_move_test PRIVATE src)
target_link_libraries(folder_move_test PRIVATE Qt6::Core ZLIB::ZLIB ${EMUJI_CHDR_TARGET})
qt_add_resources(folder_move_test "folder_move_test_data" PREFIX /emuji FILES data/systems.json)

# The controller's buttons, on a virtual one.
add_executable(pad_test EXCLUDE_FROM_ALL tests/pad_test.cpp src/app/Settings.cpp src/app/Settings.h src/input/GamepadNavigator.cpp src/input/GamepadNavigator.h
    src/input/InputManager.cpp src/input/PadButtons.cpp src/core/Platform.cpp src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp)
target_include_directories(pad_test PRIVATE src src/core third_party/libretro)
target_link_libraries(pad_test PRIVATE Qt6::Core Qt6::Gui Qt6::Qml ${EMUJI_SDL_TARGET} ZLIB::ZLIB ${EMUJI_CHDR_TARGET})
qt_add_resources(pad_test "pad_test_data" PREFIX /emuji FILES data/systems.json)

# Emuji itself moving its folder: same disk, another one, cut short.
add_executable(folder_mover_test EXCLUDE_FROM_ALL tests/folder_mover_test.cpp src/app/FolderMover.cpp src/app/FolderMover.h src/app/Settings.cpp
    ${EMUJI_LIBRARY_SOURCES} ${EMUJI_SAVES_SOURCES} src/saves/SaveKeeper.cpp src/saves/SaveKeeper.h
    src/core/SystemCatalog.cpp src/core/Picture.cpp src/core/DiscImage.cpp src/core/Platform.cpp src/core/SavesLock.cpp src/core/Background.cpp)
target_include_directories(folder_mover_test PRIVATE src src/core third_party/libretro)
target_link_libraries(folder_mover_test PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Network ZLIB::ZLIB ${EMUJI_CHDR_TARGET} PkgConfig::ARCHIVE)
target_link_libraries(folder_mover_test PRIVATE ${EMUJI_SECRET_LIBS})
qt_add_resources(folder_mover_test "folder_mover_test_data" PREFIX /emuji FILES data/systems.json)

# Background jobs waited for at exit (Windows and Linux).
add_executable(background_test EXCLUDE_FROM_ALL tests/background_test.cpp src/core/Background.cpp)
target_include_directories(background_test PRIVATE src)
target_link_libraries(background_test PRIVATE Qt6::Core)

# The library's order: VI, VII, VIII, IX; 2 before 10 (Windows and Linux).
add_executable(natural_sort_test EXCLUDE_FROM_ALL tests/natural_sort_test.cpp src/library/NaturalSort.cpp)
target_include_directories(natural_sort_test PRIVATE src)
target_link_libraries(natural_sort_test PRIVATE Qt6::Core)
qt_add_resources(natural_sort_test "natural_sort_test_data" PREFIX /emuji FILES data/series.json)

enable_testing()
add_test(NAME importer COMMAND importer_check)
add_test(NAME disc_limits COMMAND disc_limits_test)
add_test(NAME crash_log COMMAND crash_log_test)
add_test(NAME zip_limits COMMAND zip_limits_test)
add_test(NAME resumable_download COMMAND resumable_download_test)
add_test(NAME folder_move COMMAND folder_move_test)
add_test(NAME folder_mover COMMAND folder_mover_test)
add_test(NAME pad COMMAND pad_test)
set_tests_properties(pad PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
add_test(NAME picture COMMAND picture_test)
add_test(NAME save_sets COMMAND save_sets_test)
add_test(NAME background COMMAND background_test)
add_test(NAME natural_sort COMMAND natural_sort_test)
add_test(NAME library COMMAND library_test)
set_tests_properties(library PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
# Saves follow their game when it is renamed, and two games never share one:
# where a mistake loses a user's saves. On every system.
add_test(NAME rename COMMAND rename_test)
add_test(NAME collision COMMAND collision_test)
add_test(NAME cover_trim COMMAND cover_trim_test)
set_tests_properties(cover_trim rename collision PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
if(NOT WIN32) # these need a home and a trash of their own
    add_test(NAME remove COMMAND remove_test)
    add_test(NAME bug_report COMMAND bug_report_test)
    set_tests_properties(remove bug_report PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endif()

# fakesave: whole games in a real core host, for their saves.
add_library(fakesave MODULE EXCLUDE_FROM_ALL tests/fakesave.c)
target_include_directories(fakesave PRIVATE third_party/libretro)
set_target_properties(fakesave PROPERTIES PREFIX "" C_VISIBILITY_PRESET default)
add_test(NAME saves COMMAND saves_test $<TARGET_FILE:emuji> $<TARGET_FILE:fakesave>)
add_test(NAME core_update COMMAND core_update_test $<TARGET_FILE:fakesave> $<TARGET_FILE:emuji>)
if (NOT WIN32 AND NOT APPLE)
    add_test(NAME instance COMMAND instance_test $<TARGET_FILE:emuji> $<TARGET_FILE:fakesave>)
endif()
add_test(NAME view COMMAND view_test $<TARGET_FILE:emuji> $<TARGET_FILE:fakesave>)
set_tests_properties(view PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
add_test(NAME firmware COMMAND firmware_test)
add_test(NAME update_notice COMMAND update_notice_test)
add_test(NAME saves_lock COMMAND saves_lock_test)
add_test(NAME host COMMAND host_test $<TARGET_FILE:emuji> $<TARGET_FILE:fakesave>)

# fakevk: a libretro core drawing with Vulkan, and the check that runs it
# through the Vulkan frontend (needs a Vulkan driver: lavapipe in the CI).
add_library(fakevk MODULE EXCLUDE_FROM_ALL tests/fakevk/fakevk.c)
target_include_directories(fakevk PRIVATE third_party/libretro)
set_target_properties(fakevk PROPERTIES PREFIX "" C_VISIBILITY_PRESET default)
# fakegl: the same for OpenGL.
add_library(fakegl MODULE EXCLUDE_FROM_ALL tests/fakegl/fakegl.c)
target_include_directories(fakegl PRIVATE third_party/libretro third_party/khronos)
set_target_properties(fakegl PROPERTIES PREFIX "" C_VISIBILITY_PRESET default)
# (macOS gives the folders of the user by no variable: the checks that are
# shell scripts can't be kept apart from the user's own data there.)
if(APPLE)
add_test(NAME vulkan COMMAND ${CMAKE_SOURCE_DIR}/tests/vulkan_check.sh $<TARGET_FILE:emuji> $<TARGET_FILE:fakevk>)
add_test(NAME opengl COMMAND ${CMAKE_SOURCE_DIR}/tests/opengl_check.sh $<TARGET_FILE:emuji> $<TARGET_FILE:fakegl>)
elseif(UNIX) # needs a shell and a Vulkan driver (lavapipe in the Linux CI)
add_test(NAME vulkan COMMAND ${CMAKE_SOURCE_DIR}/tests/vulkan_check.sh $<TARGET_FILE:emuji> $<TARGET_FILE:fakevk>)
add_test(NAME screen COMMAND xvfb-run -a -s "-screen 0 1280x800x24 +extension GLX" $<TARGET_FILE:screen_test>)
# (strict_string_checks: libxkbcommon-x11 calls strndup on text with no end,
# within its length, when any window of X11 opens. The other tests keep it.)
set_tests_properties(screen PROPERTIES SKIP_RETURN_CODE 77
    ENVIRONMENT "QT_QPA_PLATFORM=xcb;LIBGL_ALWAYS_SOFTWARE=1;ASAN_OPTIONS=detect_leaks=0:strict_string_checks=0")
add_test(NAME sbi COMMAND ${CMAKE_SOURCE_DIR}/tests/sbi_check.sh $<TARGET_FILE:emuji>)
add_test(NAME opengl COMMAND ${CMAKE_SOURCE_DIR}/tests/opengl_check.sh $<TARGET_FILE:emuji> $<TARGET_FILE:fakegl>)
endif()

# Everything ctest runs: cmake --build build --target checks
add_custom_target(checks DEPENDS saves_test host_test update_notice_test saves_lock_test firmware_test view_test core_update_test $<$<PLATFORM_ID:Linux>:instance_test> importer_check disc_limits_test crash_log_test zip_limits_test
    resumable_download_test folder_move_test folder_mover_test pad_test save_sets_test picture_test background_test natural_sort_test library_test
    rename_test collision_test cover_trim_test emuji fakesave)
if(UNIX)
    add_dependencies(checks screen_test emuji fakevk fakegl fakesave remove_test rename_test collision_test cover_trim_test bug_report_test)
endif()
