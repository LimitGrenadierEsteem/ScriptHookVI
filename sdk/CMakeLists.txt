cmake_minimum_required(VERSION 3.25)
project(SunwardSDK VERSION 0.4.15 LANGUAGES CXX)
if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Sunward SDK requires Windows x64")
endif()

add_library(SunwardSDK STATIC ../src/sdk/configuration.cpp)
add_library(Sunward::SDK ALIAS SunwardSDK)
include("${CMAKE_CURRENT_SOURCE_DIR}/SunwardSDKPlugin.cmake")
target_compile_features(SunwardSDK PUBLIC cxx_std_17)
target_compile_definitions(SunwardSDK PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_include_directories(SunwardSDK PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>"
  "$<INSTALL_INTERFACE:include>")
set_target_properties(SunwardSDK PROPERTIES EXPORT_NAME SDK
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(MSVC)
  target_compile_options(SunwardSDK PRIVATE /W4 PUBLIC /EHs /EHc-)
endif()

# The standalone SDK has no dependency on the Hook DLL or its test fixtures.
# An ASI can consume this subdirectory or the installed CMake package.
include(CMakePackageConfigHelpers)
set(SUNWARD_SDK_CMAKE_DESTINATION "lib/cmake/SunwardSDK")
configure_package_config_file(SunwardSDKConfig.cmake.in
  "${CMAKE_CURRENT_BINARY_DIR}/SunwardSDKConfig.cmake"
  INSTALL_DESTINATION "${SUNWARD_SDK_CMAKE_DESTINATION}")
write_basic_package_version_file(
  "${CMAKE_CURRENT_BINARY_DIR}/SunwardSDKConfigVersion.cmake"
  VERSION "${PROJECT_VERSION}" COMPATIBILITY SameMajorVersion)
install(TARGETS SunwardSDK EXPORT SunwardSDKTargets
  ARCHIVE DESTINATION lib COMPONENT ScriptHookSDK)
install(DIRECTORY ../include/ DESTINATION include COMPONENT ScriptHookSDK
  FILES_MATCHING PATTERN "*.h")
install(EXPORT SunwardSDKTargets NAMESPACE Sunward::
  DESTINATION "${SUNWARD_SDK_CMAKE_DESTINATION}" COMPONENT ScriptHookSDK)
install(FILES
  "${CMAKE_CURRENT_BINARY_DIR}/SunwardSDKConfig.cmake"
  "${CMAKE_CURRENT_BINARY_DIR}/SunwardSDKConfigVersion.cmake"
  "${CMAKE_CURRENT_SOURCE_DIR}/SunwardSDKPlugin.cmake"
  DESTINATION "${SUNWARD_SDK_CMAKE_DESTINATION}" COMPONENT ScriptHookSDK)
install(FILES ../examples/sdk_plugin.cpp
  DESTINATION share/SunwardSDK/examples COMPONENT ScriptHookSDK)
install(FILES ../examples/standalone/CMakeLists.txt
  DESTINATION share/SunwardSDK/examples/standalone COMPONENT ScriptHookSDK)
install(FILES ../docs/sdk.md ../docs/quickstart.md DESTINATION share/SunwardSDK COMPONENT ScriptHookSDK)
