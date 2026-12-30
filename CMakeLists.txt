cmake_minimum_required(VERSION 3.13)

if (NOT DEFINED ENV{DEVKITPRO})
    message(FATAL_ERROR "DEVKITPRO is not defined!")
endif()

if (NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    if (EXISTS $ENV{DEVKITPRO}/cmake/Switch.cmake)
        set(CMAKE_TOOLCHAIN_FILE $ENV{DEVKITPRO}/cmake/Switch.cmake)
    else()
        message(FATAL_ERROR "Please install switch-cmake in devkitPro")
    endif()
endif()

set(NOX_VERSION "0.1.2")
project(nox VERSION ${NOX_VERSION} LANGUAGES C CXX)

set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Modular feature flags — toggle any subsystem independently
option(NOX_ENABLE_MTP       "Enable USB MTP server (libhaze)" ON)
option(NOX_ENABLE_FTP       "Enable FTP server (ftpsrv)" ON)
option(NOX_ENABLE_USB_HDD   "Enable USB HDD storage (libusbhsfs)" ON)
option(NOX_ENABLE_FORWARDER "Enable HOME Menu Forwarder & 3/4 CPU core hbl" ON)
option(NOX_ENABLE_AMS_PAYLOAD "Build and embed bare-metal nox_updater.bin payload" ON)

if (LTO)
    if (CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
        include(CheckIPOSupported)
        check_ipo_supported(RESULT ipo_supported OUTPUT ipo_error)
        if (ipo_supported)
            cmake_policy(SET CMP0069 NEW)
            set(CMAKE_POLICY_DEFAULT_CMP0069 NEW)
            set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
        endif()
    endif()
endif()

add_compile_options(
    "$<$<COMPILE_LANGUAGE:C>:-fno-exceptions>"
    "$<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>"
    "$<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>"
)

if (NOX_ENABLE_FORWARDER)
    add_subdirectory(hbl)
endif()

find_package(Git REQUIRED)
execute_process(
    COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE GIT_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if (GIT_COMMIT)
    set(NOX_DISPLAY_VERSION "${NOX_VERSION} [${GIT_COMMIT}]")
else()
    set(NOX_DISPLAY_VERSION "${NOX_VERSION}")
endif()

add_executable(nox
    src/main.cpp

    # Layer 2: Core services
    src/core/settings.cpp
    src/core/app_groups.cpp
    src/core/i18n.cpp
    src/core/progress.cpp
    src/core/storage.cpp
    src/core/reboot.cpp
    src/core/stream_ring.cpp
    src/core/stream_installer.cpp
    src/core/compat_bridge.cpp
    src/core/app.cpp

    # Layer 3: Custom Hekate Nyx minimalist UI (NanoVG + deko3d)
    src/ui/input.cpp
    src/ui/widgets.cpp
    src/ui/shell.cpp

    # Layer 4: Independent Feature Modules
    src/features/apps/apps_module.cpp
    src/features/files/files_module.cpp
    src/features/atmosphere/atmosphere_module.cpp
    src/features/options/options_module.cpp

    # Layer 1: Low-level Switch engine (decoupled from Sphaira)
    src/engine/source/log.cpp
    src/engine/source/evman.cpp
    src/engine/source/fs.cpp
    src/engine/source/swkbd.cpp
    src/engine/source/download.cpp
    src/engine/source/minizip_helper.cpp
    src/engine/source/threaded_file_transfer.cpp
    src/engine/source/nro.cpp
    src/engine/source/utils/utils.cpp

    # YATI installer (NSP, NSZ, XCI, XCZ)
    src/engine/source/yati/yati.cpp
    src/engine/source/yati/container/nsp.cpp
    src/engine/source/yati/container/xci.cpp
    src/engine/source/yati/source/file.cpp
    src/engine/source/yati/source/stream.cpp
    src/engine/source/yati/source/stream_file.cpp
    src/engine/source/yati/nx/es.cpp
    src/engine/source/yati/nx/keys.cpp
    src/engine/source/yati/nx/nca.cpp
    src/engine/source/yati/nx/ncz.cpp
    src/engine/source/yati/nx/ncm.cpp
    src/engine/source/yati/nx/ns.cpp
    src/engine/source/yati/nx/nxdumptool_rsa.c
    src/engine/source/yati/nx/nxdumptool/save.c
)

if (NOX_ENABLE_MTP)
    target_sources(nox PRIVATE
        src/features/mtp/mtp_vfs.cpp
        src/features/mtp/mtp_module.cpp
    )
    target_compile_definitions(nox PRIVATE NOX_ENABLE_MTP=1 ENABLE_LIBHAZE=1)
endif()

if (NOX_ENABLE_FTP)
    target_sources(nox PRIVATE src/features/ftp/ftp_module.cpp)
    target_compile_definitions(nox PRIVATE NOX_ENABLE_FTP=1 ENABLE_FTPSRV=1)
endif()

if (NOX_ENABLE_MTP AND NOX_ENABLE_FTP)
    target_sources(nox PRIVATE src/features/transfers/transfers_module.cpp)
endif()

if (NOX_ENABLE_USB_HDD)
    target_compile_definitions(nox PRIVATE NOX_ENABLE_USB_HDD=1 ENABLE_LIBUSBHSFS=1)
endif()

if (NOX_ENABLE_FORWARDER)
    target_sources(nox PRIVATE src/engine/source/owo.cpp)
    target_compile_definitions(nox PRIVATE NOX_ENABLE_FORWARDER=1)
endif()

target_compile_definitions(nox PRIVATE
    -DNOX_VERSION="${NOX_VERSION}"
    -DNOX_DISPLAY_VERSION="${NOX_DISPLAY_VERSION}"
    -DAPP_VERSION="${NOX_VERSION}"
    -DAPP_DISPLAY_VERSION="${NOX_DISPLAY_VERSION}"
    -DCURL_NO_OLDIES=1
    -DDEV_BUILD=$<BOOL:${DEV_BUILD}>
    -DZSTD_STATIC_LINKING_ONLY=1
)

target_compile_options(nox PRIVATE
    -Wall
    -Wextra
    -Wno-sign-compare
    -Wno-unused-parameter
    -Wno-missing-field-initializers
    -Wno-format-truncation
    -Wno-suggest-final-types
    --embed-dir=${CMAKE_SOURCE_DIR}/assets/embed
)

if (NOX_ENABLE_FORWARDER)
    target_compile_options(nox PRIVATE --embed-dir=${CMAKE_BINARY_DIR}/hbl)
endif()

if (NOX_ENABLE_AMS_PAYLOAD)
    target_compile_options(nox PRIVATE --embed-dir=${CMAKE_BINARY_DIR}/payload)
    target_compile_definitions(nox PRIVATE NOX_HAS_UPDATER_PAYLOAD=1)
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET FALSE)

# NanoVG (deko3d) with Sphaira patches
set(nanovg_patch_command ${CMAKE_COMMAND}
    -DGIT_EXECUTABLE=${GIT_EXECUTABLE}
    -P ${CMAKE_SOURCE_DIR}/cmake/patch_nanovg.cmake
)
FetchContent_Declare(nanovg
    GIT_REPOSITORY https://github.com/ITotalJustice/nanovg-deko3d.git
    GIT_TAG 2acb0f3
    PATCH_COMMAND ${nanovg_patch_command}
)
set(NANOVG_NO_JPEG OFF)
set(NANOVG_NO_PNG OFF)
set(NANOVG_NO_BMP ON)
set(NANOVG_NO_PSD ON)
set(NANOVG_NO_TGA ON)
set(NANOVG_NO_GIF ON)
set(NANOVG_NO_HDR ON)
set(NANOVG_NO_PIC ON)
set(NANOVG_NO_PNM ON)

# yyjson
set(YYJSON_INSTALL OFF)
set(YYJSON_DISABLE_READER OFF)
set(YYJSON_DISABLE_WRITER OFF)
set(YYJSON_DISABLE_UTILS ON)
set(YYJSON_DISABLE_FAST_FP_CONV ON)
set(YYJSON_DISABLE_NON_STANDARD ON)
set(YYJSON_DISABLE_UTF8_VALIDATION ON)
set(YYJSON_DISABLE_UNALIGNED_MEMORY_ACCESS OFF)
FetchContent_Declare(yyjson
    GIT_REPOSITORY https://github.com/ibireme/yyjson.git
    GIT_TAG 0.12.0
)

# minIni
set(MININI_LIB_NAME minIni)
set(MININI_USE_STDIO ON)
set(MININI_USE_NX OFF)
set(MININI_USE_FLOAT ON)
FetchContent_Declare(minIni
    GIT_REPOSITORY https://github.com/ITotalJustice/minIni-nx.git
    GIT_TAG 6e952b6
)

# zstd (decompression only for NSZ/XCZ)
set(ZSTD_BUILD_STATIC ON)
set(ZSTD_BUILD_SHARED OFF)
set(ZSTD_BUILD_COMPRESSION OFF)
set(ZSTD_MULTITHREAD_SUPPORT OFF)
set(ZSTD_BUILD_DECOMPRESSION ON)
set(ZSTD_BUILD_DICTBUILDER OFF)
set(ZSTD_LEGACY_SUPPORT OFF)
set(ZSTD_BUILD_PROGRAMS OFF)
set(ZSTD_BUILD_TESTS OFF)
FetchContent_Declare(zstd
    GIT_REPOSITORY https://github.com/facebook/zstd.git
    GIT_TAG v1.5.7
    SOURCE_SUBDIR build/cmake
)

set(NOX_FETCH_LIST nanovg yyjson minIni zstd)

if (NOX_ENABLE_USB_HDD)
    find_library(ntfs_3g_lib ntfs-3g)
    set(USBHSFS_GPL OFF)
    if (ntfs_3g_lib)
        set(USBHSFS_NTFS ON)
        target_compile_definitions(nox PRIVATE ENABLE_NTFS=1)
    else()
        set(USBHSFS_NTFS OFF)
    endif()
    set(USBHSFS_EXT4 OFF)
    set(USBHSFS_SXOS_DISABLE ON)
    FetchContent_Declare(libusbhsfs
        GIT_REPOSITORY https://github.com/ITotalJustice/libusbhsfs.git
        GIT_TAG 625269b
        PATCH_COMMAND ${CMAKE_COMMAND}
            -DGIT_EXECUTABLE=${GIT_EXECUTABLE}
            -DPATCH=${CMAKE_SOURCE_DIR}/cmake/patches/libusbhsfs-fixes.patch
            -P ${CMAKE_SOURCE_DIR}/cmake/apply_patch.cmake
    )
    list(APPEND NOX_FETCH_LIST libusbhsfs)
endif()

if (NOX_ENABLE_FTP)
    FetchContent_Declare(ftpsrv
        GIT_REPOSITORY https://github.com/ITotalJustice/ftpsrv.git
        GIT_TAG 7c82402
        SOURCE_SUBDIR NONE
        PATCH_COMMAND ${CMAKE_COMMAND}
            -DGIT_EXECUTABLE=${GIT_EXECUTABLE}
            -DPATCH=${CMAKE_SOURCE_DIR}/cmake/patches/ftpsrv-upload-callback.patch
            -P ${CMAKE_SOURCE_DIR}/cmake/apply_patch.cmake
        COMMAND ${CMAKE_COMMAND}
            -DGIT_EXECUTABLE=${GIT_EXECUTABLE}
            -DPATCH=${CMAKE_SOURCE_DIR}/cmake/patches/ftpsrv-bis-storage.patch
            -P ${CMAKE_SOURCE_DIR}/cmake/apply_patch.cmake
        COMMAND ${CMAKE_COMMAND}
            -DGIT_EXECUTABLE=${GIT_EXECUTABLE}
            -DPATCH=${CMAKE_SOURCE_DIR}/cmake/patches/ftpsrv-socket-fd0.patch
            -P ${CMAKE_SOURCE_DIR}/cmake/apply_patch.cmake
    )
    list(APPEND NOX_FETCH_LIST ftpsrv)
endif()

if (NOX_ENABLE_MTP)
    FetchContent_Declare(libhaze
        GIT_REPOSITORY https://github.com/R-YaTian/libhaze.git
        GIT_TAG catnip
    )
    list(APPEND NOX_FETCH_LIST libhaze)
endif()

if (NOX_ENABLE_AMS_PAYLOAD AND NOT EXISTS "${CMAKE_SOURCE_DIR}/refs/hekate/bdk/bdk.h")
    FetchContent_Declare(hekate_bdk
        GIT_REPOSITORY https://github.com/CTCaer/hekate.git
        GIT_TAG v6.5.6
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR NONE
    )
    list(APPEND NOX_FETCH_LIST hekate_bdk)
endif()

FetchContent_MakeAvailable(${NOX_FETCH_LIST})

if (NOX_ENABLE_AMS_PAYLOAD)
    if (EXISTS "${CMAKE_SOURCE_DIR}/refs/hekate/bdk/bdk.h")
        set(NOX_HEKATE_DIR "${CMAKE_SOURCE_DIR}/refs/hekate")
    else()
        set(NOX_HEKATE_DIR "${hekate_bdk_SOURCE_DIR}")
    endif()
    set(NOX_UPDATER_BIN "${CMAKE_BINARY_DIR}/payload/nox_updater.bin")
    add_custom_command(
        OUTPUT "${NOX_UPDATER_BIN}"
        COMMAND make -C "${CMAKE_SOURCE_DIR}/payload"
            HEKATE_DIR="${NOX_HEKATE_DIR}"
            BUILDDIR="${CMAKE_BINARY_DIR}/payload/obj"
            OUTPUT="${NOX_UPDATER_BIN}"
            -j4
        DEPENDS
            "${CMAKE_SOURCE_DIR}/payload/Makefile"
            "${CMAKE_SOURCE_DIR}/payload/start.S"
            "${CMAKE_SOURCE_DIR}/payload/link.ld"
            "${CMAKE_SOURCE_DIR}/payload/ffconf.h"
            "${CMAKE_SOURCE_DIR}/payload/gfx_nox.h"
            "${CMAKE_SOURCE_DIR}/payload/gfx_nox.c"
            "${CMAKE_SOURCE_DIR}/payload/main.c"
        COMMENT "Building bare-metal BPMP payload nox_updater.bin"
    )
    add_custom_target(nox_updater_payload DEPENDS "${NOX_UPDATER_BIN}")
endif()

execute_process(
    COMMAND ${nanovg_patch_command}
    WORKING_DIRECTORY ${nanovg_SOURCE_DIR}
    RESULT_VARIABLE nanovg_patch_result
)
if (NOT nanovg_patch_result EQUAL 0)
    message(FATAL_ERROR "Failed to patch nanovg")
endif()

if (NOX_ENABLE_FTP)
    set(FTPSRV_LIB_BUILD TRUE)
    set(FTPSRV_LIB_VFS_CUSTOM ${ftpsrv_SOURCE_DIR}/src/platform/nx/vfs_nx.h)
    set(FTPSRV_LIB_PATH_SIZE 0x301)
    set(FTPSRV_LIB_SESSIONS 16)
    set(FTPSRV_LIB_BUF_SIZE 1024*64)
    set(FTPSRV_LIB_CUSTOM_DEFINES
        USE_VFS_SAVE=$<BOOL:FALSE>
        USE_VFS_STORAGE=$<BOOL:FALSE>
        USE_VFS_GC=$<BOOL:FALSE>
        USE_VFS_USBHSFS=$<BOOL:FALSE>
        VFS_NX_BUFFER_IO=$<BOOL:TRUE>
        USE_VFS_USBHSFS_INIT=$<BOOL:FALSE>
        USE_VFS_ROMFS=$<BOOL:FALSE>
        FTP_SOCKET_HEADER="${ftpsrv_SOURCE_DIR}/src/platform/nx/socket_nx.h"
    )
    add_subdirectory(${ftpsrv_SOURCE_DIR} ftpsrv_build)

    add_library(ftpsrv_nx
        ${ftpsrv_SOURCE_DIR}/src/platform/nx/vfs_nx.c
        ${ftpsrv_SOURCE_DIR}/src/platform/nx/vfs/vfs_nx_none.c
        ${ftpsrv_SOURCE_DIR}/src/platform/nx/vfs/vfs_nx_root.c
        ${ftpsrv_SOURCE_DIR}/src/platform/nx/vfs/vfs_nx_fs.c
        ${ftpsrv_SOURCE_DIR}/src/platform/nx/utils.c
    )
    target_link_libraries(ftpsrv_nx PUBLIC ftpsrv)
    target_include_directories(ftpsrv_nx PUBLIC ${ftpsrv_SOURCE_DIR}/src/platform)
endif()

find_package(ZLIB REQUIRED)
find_package(CURL REQUIRED)
find_library(minizip_lib minizip REQUIRED)
find_path(minizip_inc minizip REQUIRED)
find_library(mbedcrypto_lib mbedcrypto REQUIRED)
find_path(mbedtls_inc mbedtls REQUIRED)

set_target_properties(nox PROPERTIES
    C_STANDARD 23
    C_EXTENSIONS ON
    CXX_STANDARD 26
    CXX_EXTENSIONS ON
)

target_link_libraries(nox PRIVATE
    nanovg
    yyjson
    minIni
    libzstd_static
    ${minizip_lib}
    ZLIB::ZLIB
    CURL::libcurl
    ${mbedcrypto_lib}
)

if (NOX_ENABLE_USB_HDD)
    target_link_libraries(nox PRIVATE libusbhsfs)
endif()
if (NOX_ENABLE_FTP)
    target_link_libraries(nox PRIVATE ftpsrv_nx)
endif()
if (NOX_ENABLE_MTP)
    target_link_libraries(nox PRIVATE haze)
endif()

target_include_directories(nox PRIVATE
    src
    src/engine/compat
    src/engine/include
    src/engine/include/yati/nx/nxdumptool
    ${minizip_inc}
    ${mbedtls_inc}
)

if (NOX_ENABLE_FORWARDER)
    add_dependencies(nox hbl_nso hbl_npdm)
endif()
if (NOX_ENABLE_AMS_PAYLOAD)
    add_dependencies(nox nox_updater_payload)
endif()

nx_generate_nacp(
    OUTPUT nox.nacp
    NAME Nox
    AUTHOR Nox
    VERSION ${NOX_VERSION}
)

nx_create_nro(nox
    OUTPUT ${CMAKE_BINARY_DIR}/nox.nro
    ICON ${CMAKE_SOURCE_DIR}/assets/icon.jpg
    NACP nox.nacp
)

file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/switch/nox)
add_custom_command(
    TARGET nox_nro POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_BINARY_DIR}/nox.nro
        ${CMAKE_BINARY_DIR}/switch/nox/nox.nro
)

message(STATUS "Generating NRO at: ${CMAKE_BINARY_DIR}/nox.nro")
