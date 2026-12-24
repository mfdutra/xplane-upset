cmake_minimum_required(VERSION 3.24)

# X-Plane runs on both Mac architectures. Must be set before project().
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "")

project(xplane-upset VERSION 0.1.1 LANGUAGES C CXX)
set(UPSET_VERSION_SUFFIX "-beta.1")  # empty for a final release

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Static runtime on Windows, so users need no Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(UPSET_BUILD_TESTS "Build unit tests" ON)
set(XPLANE_ROOT "" CACHE PATH "X-Plane 12 folder used by the install-plugin target")

include(FetchContent)

FetchContent_Declare(xpsdk
  URL https://github.com/X-Plane/xpsdk/releases/download/xpsdk_4.4.0-r2/XPSDK440-r2.zip
  URL_HASH SHA256=f27e8b5cd9d07d9c907709380fefe9f12b3d8a650855400bba7026ffbc3a4a74)

# Optional httplib features we do not use; off, so that the plugin does not
# depend on libraries that happen to be installed on the build machine.
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZSTD_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_NON_BLOCKING_GETADDRINFO OFF CACHE BOOL "" FORCE)
set(HTTPLIB_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(httplib
  GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
  GIT_TAG v0.72.0 GIT_SHALLOW ON)
FetchContent_Declare(json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG v3.12.0 GIT_SHALLOW ON)
FetchContent_MakeAvailable(xpsdk httplib json)

if(MSVC)
  add_compile_options(/W4 /utf-8 /permissive-)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra)
endif()

# --- Core: no X-Plane dependency, fully unit-testable -----------------------
find_package(Threads REQUIRED)
add_library(upset_core STATIC
  src/core/config.cpp
  src/core/engine.cpp
  src/core/web_server.cpp)
target_include_directories(upset_core PUBLIC src)
target_link_libraries(upset_core PUBLIC nlohmann_json::nlohmann_json
                                 PRIVATE httplib::httplib Threads::Threads)

# --- Plugin -----------------------------------------------------------------
add_library(upset_plugin MODULE src/plugin/plugin.cpp src/plugin/sim.cpp src/plugin/g_meter.cpp)
target_link_libraries(upset_plugin PRIVATE upset_core)
target_include_directories(upset_plugin SYSTEM PRIVATE ${xpsdk_SOURCE_DIR}/CHeaders/XPLM)
target_compile_definitions(upset_plugin PRIVATE
  XPLM200 XPLM210 XPLM300 XPLM301 XPLM303 XPLM400 XPLM410 XPLM411 XPLM420 XPLM430 XPLM440
  UPSET_VERSION="${PROJECT_VERSION}${UPSET_VERSION_SUFFIX}")

if(APPLE)
  set(PLATFORM_DIR mac_x64)
  target_compile_definitions(upset_plugin PRIVATE APL=1 IBM=0 LIN=0)
  target_link_libraries(upset_plugin PRIVATE ${xpsdk_SOURCE_DIR}/Libraries/Mac/XPLM.framework)
elseif(WIN32)
  set(PLATFORM_DIR win_x64)
  target_compile_definitions(upset_plugin PRIVATE APL=0 IBM=1 LIN=0)
  target_link_libraries(upset_plugin PRIVATE ${xpsdk_SOURCE_DIR}/Libraries/Win/XPLM_64.lib)
else()
  set(PLATFORM_DIR lin_x64)
  target_compile_definitions(upset_plugin PRIVATE APL=0 IBM=0 LIN=1)
  # XPLM symbols are resolved by X-Plane when it loads the plugin.
  target_link_options(upset_plugin PRIVATE -static-libstdc++ -static-libgcc -Wl,--exclude-libs,ALL)
endif()

set(PLUGIN_DIR ${CMAKE_BINARY_DIR}/plugin/xplane-upset)
set_target_properties(upset_plugin PROPERTIES
  PREFIX "" OUTPUT_NAME xplane-upset SUFFIX .xpl
  # The generator expression stops Visual Studio appending Debug/Release.
  LIBRARY_OUTPUT_DIRECTORY "${PLUGIN_DIR}/$<1:${PLATFORM_DIR}>")
file(GLOB WEB_FILES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/web/*)
add_custom_target(web_files ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory ${PLUGIN_DIR}/web
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${WEB_FILES} ${PLUGIN_DIR}/web
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/LICENSE
          ${CMAKE_SOURCE_DIR}/LICENSE-EXCEPTION.md ${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md ${PLUGIN_DIR}
  VERBATIM)
add_dependencies(upset_plugin web_files)

if(XPLANE_ROOT)
  add_custom_target(install-plugin
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${PLUGIN_DIR} ${XPLANE_ROOT}/Resources/plugins/xplane-upset
    DEPENDS upset_plugin VERBATIM)
endif()

# --- Tests ------------------------------------------------------------------
if(UPSET_BUILD_TESTS)
  FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.16.1 GIT_SHALLOW ON)
  FetchContent_MakeAvailable(Catch2)
  list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
  enable_testing()
  include(Catch)
  add_executable(upset_tests tests/config_test.cpp tests/engine_test.cpp tests/g_gauge_test.cpp
                             tests/web_server_test.cpp)
  target_link_libraries(upset_tests PRIVATE upset_core httplib::httplib Catch2::Catch2WithMain)
  target_compile_definitions(upset_tests PRIVATE WEB_ROOT="${CMAKE_SOURCE_DIR}/web")
  catch_discover_tests(upset_tests)
endif()
