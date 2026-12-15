cmake_minimum_required(VERSION 3.25)
project(dope VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Enable Qt Meta-Object Compiler & Resources
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Export compile commands for IDE integration
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Find Qt 6
if(WIN32 AND NOT DEFINED CMAKE_PREFIX_PATH)
    set(CMAKE_PREFIX_PATH "C:/Qt/6.7.3/mingw_64")
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg Network)

# Global compiler warning flags
if(MSVC)
    add_compile_options(/W4 /permissive- /Zc:__cplusplus /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# libcurl (bundled third_party/curl if present, otherwise system/vcpkg CURL)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/curl/CMakeLists.txt")
    set(BUILD_CURL_EXE OFF CACHE INTERNAL "" FORCE)
    set(BUILD_TESTING OFF CACHE INTERNAL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE INTERNAL "" FORCE)
    set(CURL_STATICLIB ON CACHE INTERNAL "" FORCE)
    set(CURL_ENABLE_SSL ON CACHE INTERNAL "" FORCE)
    if(WIN32)
        set(CURL_USE_SCHANNEL ON CACHE INTERNAL "" FORCE)
    else()
        find_package(OpenSSL REQUIRED)
        set(CURL_USE_OPENSSL ON CACHE INTERNAL "" FORCE)
    endif()
    set(ENABLE_CURL_MANUAL OFF CACHE INTERNAL "" FORCE)
    set(ENABLE_ARES OFF CACHE INTERNAL "" FORCE)
    set(HTTP_ONLY ON CACHE INTERNAL "" FORCE)
    add_subdirectory(third_party/curl EXCLUDE_FROM_ALL)
    set(DOPE_CURL_TARGET libcurl)
    set(DOPE_CURL_INC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/curl/include")
    set(DOPE_CURL_STATIC_DEF CURL_STATICLIB=1)
else()
    if(NOT WIN32)
        find_package(OpenSSL REQUIRED)
    endif()
    find_package(CURL REQUIRED)
    set(DOPE_CURL_TARGET CURL::libcurl)
    set(DOPE_CURL_INC "")
    set(DOPE_CURL_STATIC_DEF "")
endif()

# Boost headers for libtorrent
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/boost")
    set(BOOST_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/boost")
    set(Boost_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/boost")
    set(DOPE_BOOST_INC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/boost")
else()
    set(DOPE_BOOST_INC "")
endif()
find_package(Boost REQUIRED)

# libtorrent 2.0.x (bundled third_party/libtorrent if present, otherwise system/vcpkg)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libtorrent/CMakeLists.txt")
    set(BUILD_SHARED_LIBS OFF CACHE INTERNAL "" FORCE)
    set(static_runtime OFF CACHE INTERNAL "" FORCE)
    set(build_tests OFF CACHE INTERNAL "" FORCE)
    set(build_examples OFF CACHE INTERNAL "" FORCE)
    set(build_tools OFF CACHE INTERNAL "" FORCE)
    set(python-bindings OFF CACHE INTERNAL "" FORCE)
    set(dht ON CACHE INTERNAL "" FORCE)
    set(encryption ON CACHE INTERNAL "" FORCE)
    set(exceptions ON CACHE INTERNAL "" FORCE)
    set(gnutls OFF CACHE INTERNAL "" FORCE)
    add_subdirectory(third_party/libtorrent EXCLUDE_FROM_ALL)
    set(DOPE_TORRENT_TARGET torrent-rasterbar)
    set(DOPE_TORRENT_INC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libtorrent/include")
else()
    find_package(LibtorrentRasterbar CONFIG QUIET)
    if(NOT LibtorrentRasterbar_FOUND)
        find_package(LibtorrentRasterbar REQUIRED)
    endif()
    set(DOPE_TORRENT_TARGET LibtorrentRasterbar::torrent-rasterbar)
    set(DOPE_TORRENT_INC "")
endif()

# Core static library
add_library(dope_core STATIC
    src/db/sqlite3.c
    src/db/Database.cpp
    src/common/Sha256.cpp
    src/common/UpdateChecker.cpp
    src/direct/DirectDownloader.cpp
    src/torrent/TorrentEngine.cpp
    src/media/HlsParser.cpp
    src/media/DashParser.cpp
    src/media/MediaDetector.cpp
    src/media/StreamDownloader.cpp
    src/ipc/NamedPipeBridge.cpp
    src/core/DownloadManager.cpp
    src/core/Application.cpp
)

target_include_directories(dope_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/db
    ${DOPE_CURL_INC}
    ${DOPE_TORRENT_INC}
    ${DOPE_BOOST_INC}
)

# SQLite compilation definitions
target_compile_definitions(dope_core PRIVATE
    SQLITE_THREADSAFE=1
    SQLITE_ENABLE_WAL=1
    SQLITE_ENABLE_FTS5=1
    SQLITE_DEFAULT_MEMSTATUS=0
    ${DOPE_CURL_STATIC_DEF}
    BOOST_ASIO_ENABLE_CANCELIO
    BOOST_ASIO_NO_DEPRECATED
)

if(WIN32)
    target_link_libraries(dope_core PUBLIC
        Qt6::Core
        Qt6::Network
        ${DOPE_CURL_TARGET}
        ${DOPE_TORRENT_TARGET}
        shell32
        shlwapi
        ole32
        ws2_32
        crypt32
        secur32
        wldap32
        bcrypt
        iphlpapi
        dbghelp
    )
else()
    find_package(Threads REQUIRED)
    target_link_libraries(dope_core PUBLIC
        Qt6::Core
        Qt6::Network
        ${DOPE_CURL_TARGET}
        OpenSSL::SSL
        OpenSSL::Crypto
        ${DOPE_TORRENT_TARGET}
        Threads::Threads
        ${CMAKE_DL_LIBS}
    )
endif()

# UI library
add_library(dope_ui STATIC
    src/ui/TransferTableModel.cpp
    src/ui/SegmentDelegate.cpp
    src/ui/widgets/SpeedGraphWidget.hpp
    src/ui/widgets/SpeedGraphWidget.cpp
    src/ui/widgets/SegmentMapWidget.hpp
    src/ui/widgets/SegmentMapWidget.cpp
    src/ui/dialogs/AddUrlDialog.cpp
    src/ui/dialogs/AddTorrentDialog.cpp
    src/ui/dialogs/SettingsDialog.cpp
    src/ui/dialogs/MediaSelectionDialog.cpp
    src/ui/dialogs/DownloadProgressDialog.cpp
    src/ui/dialogs/DownloadConfirmDialog.cpp
    src/ui/dialogs/DownloadCompleteDialog.cpp
    src/ui/dialogs/DeleteConfirmDialog.hpp
    src/ui/dialogs/DeleteConfirmDialog.cpp
    src/ui/dialogs/AboutDialog.hpp
    src/ui/dialogs/AboutDialog.cpp
    src/ui/MainWindow.cpp
    src/ui/Translations.hpp
    src/ui/Translations.cpp
)

target_include_directories(dope_ui PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(dope_ui PUBLIC
    dope_core
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
    Qt6::Network
)
if(WIN32)
    target_link_libraries(dope_ui PUBLIC dwmapi)
endif()

# Windows executable target
set(DOPE_SOURCES
    src/main.cpp
    resources/dope.qrc
)

if(WIN32)
    list(APPEND DOPE_SOURCES resources/dope.rc)
endif()

if(WIN32)
    add_executable(dope WIN32 ${DOPE_SOURCES})
    target_link_libraries(dope PRIVATE dope_ui dope_core Qt6::Widgets Qt6::Network dwmapi)
else()
    add_executable(dope ${DOPE_SOURCES})
    target_link_libraries(dope PRIVATE dope_ui dope_core Qt6::Widgets Qt6::Network)
endif()

# UI translations (Qt Linguist). To add a language, list translations/dope_<locale>.ts here and run
#   cmake --build build --target update_translations
# Compiled .qm files are embedded into dope under :/i18n. See docs/translating.md.
set(DOPE_TS_FILES
    translations/dope_en.ts
)
find_package(Qt6 QUIET COMPONENTS LinguistTools)
if(Qt6LinguistTools_FOUND)
    if(Qt6_VERSION VERSION_GREATER_EQUAL 6.7)
        qt_add_translations(dope
            SOURCE_TARGETS dope dope_ui
            TS_FILES ${DOPE_TS_FILES}
            RESOURCE_PREFIX /i18n
            LUPDATE_OPTIONS -locations relative
        )
    else()
        # Qt 6.2 - 6.6 (e.g. Ubuntu 24.04 packages) has no SOURCE_TARGETS: pass the sources explicitly.
        get_target_property(DOPE_UI_SOURCES dope_ui SOURCES)
        qt_add_translations(dope
            TS_FILES ${DOPE_TS_FILES}
            SOURCES src/main.cpp ${DOPE_UI_SOURCES}
            INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/src
            RESOURCE_PREFIX /i18n
            LUPDATE_OPTIONS -locations relative
        )
    endif()
else()
    message(WARNING "Qt6 LinguistTools not found: building DOPE without UI translations. "
                    "Install Qt Linguist tools (Debian/Ubuntu: qt6-tools-dev qt6-l10n-tools, MSYS2: qt6-tools).")
endif()

# Windows Chromium Native Messaging Host binary
add_executable(dope-msg-host
    src/ipc/NativeMessagingHost.cpp
)
target_include_directories(dope-msg-host PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(dope-msg-host PRIVATE
    Qt6::Core
    Qt6::Network
)

# Reproducible loopback engine benchmark runner
add_executable(dope_bench
    tools/dope_bench.cpp
)
target_link_libraries(dope_bench PRIVATE
    dope_core
    Qt6::Core
)

# CTest testing infrastructure
enable_testing()
add_subdirectory(tests)
