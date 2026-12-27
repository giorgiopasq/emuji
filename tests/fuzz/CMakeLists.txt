# SPDX-License-Identifier: GPL-3.0-or-later
# Fuzzing: the code that reads files of unknown origin (discs, cue sheets,
# archives, databases), fed with millions of broken ones, with the address
# and undefined-behaviour checks on. A project of its own; needs clang.
#   cmake -S tests/fuzz -B build-fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang
#   cmake --build build-fuzz && tests/fuzz/run.sh build-fuzz 60
cmake_minimum_required(VERSION 3.21)
project(emuji_fuzz LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
find_package(Qt6 6.4 REQUIRED COMPONENTS Core)
qt_standard_project_setup()
find_package(ZLIB REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(ARCHIVE REQUIRED IMPORTED_TARGET libarchive)
pkg_check_modules(CHDR REQUIRED IMPORTED_TARGET libchdr)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
add_compile_options(-g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fsanitize=fuzzer-no-link)
add_link_options(-fsanitize=address,undefined)

add_library(readers STATIC
    ${ROOT}/src/core/DiscImage.cpp
    ${ROOT}/src/core/Platform.cpp
    ${ROOT}/src/core/ResumeManifest.cpp
    ${ROOT}/src/core/StateFile.cpp
    ${ROOT}/src/core/SystemCatalog.cpp
    ${ROOT}/src/core/ZipReader.cpp
    ${ROOT}/src/library/NaturalSort.cpp
    ${ROOT}/src/library/covers/CoverDatabase.cpp
    ${ROOT}/src/library/covers/CoverMatcher.cpp
    ${ROOT}/src/library/import/ArchiveExtractor.cpp
    ${ROOT}/src/library/import/GameDetector.cpp)
target_include_directories(readers PUBLIC ${ROOT}/src)
target_link_libraries(readers PUBLIC Qt6::Core ZLIB::ZLIB PkgConfig::ARCHIVE PkgConfig::CHDR)

foreach(name disc cue zip archive titles state)
    add_executable(fuzz_${name} fuzz_${name}.cpp)
    target_link_libraries(fuzz_${name} PRIVATE readers -fsanitize=fuzzer)
    qt_add_resources(fuzz_${name} "fuzz_${name}_data" PREFIX /emuji BASE ${ROOT}
        FILES ${ROOT}/data/systems.json ${ROOT}/data/series.json)
endforeach()
