# ODRYSS - Windows-first browser built on CEF.
#
# Build (Windows):
#   cmake -B build -G "Visual Studio 17 2022" -A x64
#   cmake --build build --config Release
#
# Build (Linux):
#   cmake -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build -j2
#
# CEF is expected at third_party/cef (see scripts/fetch_cef.ps1).

cmake_minimum_required(VERSION 3.19)

project(odryss LANGUAGES C CXX)

# Match CEF's static CRT (/MT). CEF's official binaries (libcef.lib) are
# built with the static runtime, and CEF's own target macros put /MT on the
# targets that go through them. Targets defined directly in this file
# (odryss_sqlite, odryss_tests) would otherwise use CMake's default /MD, and
# mixing the two makes the linker pull BOTH libucrt.lib (static) and
# msvcrt.lib (DLL): LNK4098 noise plus unresolved __imp_* imports for the
# /MD objects (seen as __imp_strspn from the SQLite amalgamation).
# cmake_minimum_required above is >= 3.15, so policy CMP0091 is NEW and this
# variable is honored for every target created in this scope.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(ODRYSS_VERSION "0.9.15" CACHE STRING "ODRYSS application version")
option(ODRYSS_ENABLE_SANDBOX "Link the CEF sandbox on Windows (strongly recommended)" ON)
option(ODRYSS_BUILD_TESTS "Build unit tests" ON)

set(CEF_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cef" CACHE PATH "CEF binary distribution root")

list(APPEND CMAKE_MODULE_PATH "${CEF_ROOT}/cmake")
find_package(CEF REQUIRED)
add_subdirectory(${CEF_LIBCEF_DLL_WRAPPER_PATH} libcef_dll_wrapper)
ADD_LOGICAL_TARGET("libcef_lib" "${CEF_LIB_DEBUG}" "${CEF_LIB_RELEASE}")

include_directories(
  ${CEF_ROOT}
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/tweetnacl
)

if(OS_WINDOWS)
  enable_language(RC)
  # rc.exe resolves quoted resource paths (e.g. the icon) relative to the
  # working directory, so add the repo root as an include directory.
  set_source_files_properties(resources/win/odryss.rc PROPERTIES
    COMPILE_FLAGS "/I \"${CMAKE_CURRENT_SOURCE_DIR}\"")
endif()

# ---------------------------------------------------------------------------
# Sources
# ---------------------------------------------------------------------------
set(ODRYSS_CORE_SRCS
  src/app/app_context.cpp
  src/app/odr_app.cpp
  src/bridge/bridge_api.cpp
  src/bridge/bridge_router.cpp
  src/cef/client_handler.cpp
  src/cef/favicon_download_client.cpp
  src/cef/request_handler.cpp
  src/cef/telegram_policy.cpp
  src/cef/odr_scheme.cpp
  src/cef/main_window.cpp
  src/cef/window_manager.cpp
  src/downloads/download_manager.cpp
  src/extensions/extension_manager.cpp
  src/history/history_service.cpp
  src/messaging/signal_rpc_process.cpp
  src/messaging/signal_service.cpp
  src/bookmarks/bookmark_service.cpp
  src/navigation/search_engines.cpp
  src/navigation/url_utils.cpp
  src/navigation/zoom_utils.cpp
  src/privacy/filter_rules.cpp
  src/privacy/privacy_engine.cpp
  src/privacy/permissions_service.cpp
  src/settings/settings_service.cpp
  src/storage/database.cpp
  src/tabs/tab_manager.cpp
  src/update/release_selector.cpp
  src/update/semver.cpp
  src/update/update_config.cpp
  src/update/update_key.cpp
  src/update/update_manifest.cpp
  src/update/update_service.cpp
  src/update/url_guard.cpp
  src/platform/paths.cpp
  src/util/http_server.cpp
  src/util/json.cpp
  src/util/log.cpp
  src/util/strings.cpp
)

set(ODRYSS_WINDOWS_SRCS
  src/app/main_win.cpp
  src/platform/clipboard_win.cpp
  src/platform/crash_handler_win.cpp
  src/platform/paths_win.cpp
  src/platform/process_stats_win.cpp
  src/platform/window_drag_win.cpp
  src/update/update_platform_win.cpp
)

set(ODRYSS_LINUX_SRCS
  src/app/main_linux.cpp
  src/platform/clipboard_linux.cpp
  src/platform/crash_handler_linux.cpp
  src/platform/paths_linux.cpp
  src/platform/process_stats_linux.cpp
  src/platform/window_drag_linux.cpp
  src/update/update_platform_stub.cpp
)

set(ODRYSS_ALL_SRCS ${ODRYSS_CORE_SRCS})
if(OS_WINDOWS)
  list(APPEND ODRYSS_ALL_SRCS ${ODRYSS_WINDOWS_SRCS} resources/win/odryss.rc)
elseif(OS_LINUX)
  list(APPEND ODRYSS_ALL_SRCS ${ODRYSS_LINUX_SRCS})
endif()

# ---------------------------------------------------------------------------
# Sources shared with the unit tests (CEF-free logic).
# ---------------------------------------------------------------------------
set(ODRYSS_TEST_ONLY_SRCS
  src/bookmarks/bookmark_service.cpp
  src/history/history_service.cpp
  src/cef/telegram_policy.cpp
  src/navigation/search_engines.cpp
  src/navigation/url_utils.cpp
  src/navigation/zoom_utils.cpp
  src/privacy/filter_rules.cpp
  src/privacy/privacy_engine.cpp
  src/privacy/permissions_service.cpp
  src/messaging/signal_rpc_process.cpp
  src/settings/settings_service.cpp
  src/storage/database.cpp
  src/update/release_selector.cpp
  src/update/semver.cpp
  src/update/update_config.cpp
  src/update/update_key.cpp
  src/update/update_manifest.cpp
  src/update/url_guard.cpp
  src/util/http_server.cpp
  src/util/json.cpp
  src/util/log.cpp
  src/util/strings.cpp
)

# ---------------------------------------------------------------------------
# Crypto (Ed25519) shared by the browser, the unit tests and the signer tool
# ---------------------------------------------------------------------------
add_library(odryss_crypto STATIC
  third_party/tweetnacl/tweetnacl.c
  src/update/ed25519.cpp
)
target_include_directories(odryss_crypto PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/tweetnacl
)
if(OS_WINDOWS)
  target_link_libraries(odryss_crypto PUBLIC bcrypt)
endif()

# ---------------------------------------------------------------------------
# Main target (Windows: client DLL + CEF bootstrap launcher; Linux: exe)
# ---------------------------------------------------------------------------
if(OS_WINDOWS)
  # CEF 158 (Chrome runtime) removed the cef_sandbox static library from
  # binary distributions. To keep the Chromium sandbox ENABLED, the client
  # is built as a DLL exporting RunWinMain and launched through CEF's
  # bootstrap.exe (copied to odryss.exe; it loads odryss.dll by basename).
  add_library(odryss SHARED ${ODRYSS_ALL_SRCS})
else()
  add_executable(odryss ${ODRYSS_ALL_SRCS})
endif()
SET_CEF_TARGET_OUT_DIR(odryss)
SET_LIBRARY_TARGET_PROPERTIES(odryss)

if(OS_WINDOWS)
  set_target_properties(odryss PROPERTIES PREFIX "")  # odryss.dll, not libodryss.dll
  target_link_libraries(odryss PRIVATE libcef_lib libcef_dll_wrapper ${CEF_STANDARD_LIBS})
  # Updater platform layer: HTTPS via WinHTTP (Schannel), SHA-256 via CNG.
  # dbghelp: crash handler minidumps (MiniDumpWriteDump).
  target_link_libraries(odryss PRIVATE winhttp bcrypt dbghelp)
  # Sandbox support comes from CEF's bootstrap.exe (copied next to the DLL).
  add_custom_command(TARGET odryss POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CEF_BINARY_DIR_RELEASE}/bootstrap.exe"
            "$<TARGET_FILE_DIR:odryss>/odryss.exe"
    VERBATIM)
  if(ODRYSS_ENABLE_SANDBOX)
    target_compile_definitions(odryss PRIVATE ODRYSS_ENABLE_SANDBOX=1)
  endif()
elseif(OS_LINUX)
  SET_EXECUTABLE_TARGET_PROPERTIES(odryss)
  target_link_libraries(odryss PRIVATE libcef_lib libcef_dll_wrapper ${CEF_STANDARD_LIBS})
  find_package(Threads REQUIRED)
  target_link_libraries(odryss PRIVATE Threads::Threads)
endif()

target_compile_definitions(odryss PRIVATE
  ODRYSS_VERSION="${ODRYSS_VERSION}"
  ODRYSS_CEF_VERSION="${CEF_VERSION}"
)
target_link_libraries(odryss PRIVATE odryss_crypto)

# ---------------------------------------------------------------------------
# SQLite (used by the main executable and the tests)
# ---------------------------------------------------------------------------
add_library(odryss_sqlite STATIC third_party/sqlite/sqlite3.c)
target_compile_definitions(odryss_sqlite PRIVATE
  SQLITE_THREADSAFE=1
  SQLITE_DEFAULT_WAL_SYNCHRONOUS=1
  SQLITE_ENABLE_FTS5
)
if(NOT OS_WINDOWS)
  target_link_libraries(odryss_sqlite PRIVATE ${CMAKE_DL_LIBS})
endif()

target_link_libraries(odryss PRIVATE odryss_sqlite)

# ---------------------------------------------------------------------------
# Deploy runtime files next to the executable
# ---------------------------------------------------------------------------
# COPY_FILES from CEF flattens paths, so deploy our resource trees with a
# custom macro that keeps relative structure.
macro(ODRYSS_COPY_DIR target dir dest)
  file(GLOB_RECURSE _files RELATIVE "${dir}" CONFIGURE_DEPENDS "${dir}/*")
  foreach(_f ${_files})
    set(_src "${dir}/${_f}")
    set(_dst "${dest}/${_f}")
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_src}" "${_dst}"
      VERBATIM)
  endforeach()
endmacro()

COPY_FILES(odryss "${CEF_BINARY_FILES}" "${CEF_BINARY_DIR}" "${CEF_TARGET_OUT_DIR}")
COPY_FILES(odryss "${CEF_RESOURCE_FILES}" "${CEF_RESOURCE_DIR}" "${CEF_TARGET_OUT_DIR}")
ODRYSS_COPY_DIR(odryss "${CMAKE_CURRENT_SOURCE_DIR}/ui" "${CEF_TARGET_OUT_DIR}/ui")
ODRYSS_COPY_DIR(odryss "${CMAKE_CURRENT_SOURCE_DIR}/assets" "${CEF_TARGET_OUT_DIR}/assets")

# ---------------------------------------------------------------------------
# Unit tests (platform-neutral logic only; no CEF linkage)
# ---------------------------------------------------------------------------
if(ODRYSS_BUILD_TESTS)
  enable_testing()
  set(ODRYSS_TEST_SRCS
    tests/unit/test_main.cpp
    tests/unit/test_json.cpp
    tests/unit/test_url_utils.cpp
    tests/unit/test_telegram_policy.cpp
    tests/unit/test_signal_rpc_process.cpp
    tests/unit/test_http_server.cpp
    tests/unit/test_search_engines.cpp
    tests/unit/test_filter_rules.cpp
    tests/unit/test_bookmarks.cpp
    tests/unit/test_settings.cpp
    tests/unit/test_update.cpp
    tests/unit/test_zoom.cpp
  )
  add_executable(odryss_tests ${ODRYSS_TEST_SRCS})
  target_compile_features(odryss_tests PRIVATE cxx_std_17)
  target_include_directories(odryss_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite
  )
  target_link_libraries(odryss_tests PRIVATE odryss_sqlite odryss_crypto)
  find_package(Threads REQUIRED)
  target_link_libraries(odryss_tests PRIVATE Threads::Threads)
  target_sources(odryss_tests PRIVATE ${ODRYSS_TEST_ONLY_SRCS})
  add_test(NAME odryss_unit COMMAND odryss_tests)
endif()

# ---------------------------------------------------------------------------
# Release / test tooling (console executables, no CEF dependency)
# ---------------------------------------------------------------------------
add_executable(odryss_sign src/tools/odr_sign.cpp)
target_link_libraries(odryss_sign PRIVATE odryss_crypto)
set_target_properties(odryss_sign PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools"
  CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

# Update pipeline probe + loopback release server (scripts/test-updater.ps1).
set(ODRYSS_PROBE_SRCS
  src/tools/odr_update_probe.cpp
  src/update/release_selector.cpp
  src/update/semver.cpp
  src/update/update_config.cpp
  src/update/update_key.cpp
  src/update/update_manifest.cpp
  src/update/url_guard.cpp
  src/util/json.cpp
  src/util/log.cpp
  src/util/strings.cpp
)
if(OS_WINDOWS)
  list(APPEND ODRYSS_PROBE_SRCS src/update/update_platform_win.cpp)
elseif(OS_LINUX)
  list(APPEND ODRYSS_PROBE_SRCS src/update/update_platform_stub.cpp)
endif()
add_executable(odryss_update_probe ${ODRYSS_PROBE_SRCS})
target_link_libraries(odryss_update_probe PRIVATE odryss_crypto)
if(OS_WINDOWS)
  target_link_libraries(odryss_update_probe PRIVATE ws2_32 winhttp bcrypt)
endif()
set_target_properties(odryss_update_probe PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools"
  CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
