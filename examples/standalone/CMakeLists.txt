cmake_minimum_required(VERSION 3.25)
project(MyASI LANGUAGES CXX)
find_package(SunwardSDK 0.4.14 CONFIG REQUIRED)
add_library(MyASI MODULE ../sdk_plugin.cpp)
target_link_libraries(MyASI PRIVATE Sunward::SDK)
set_target_properties(MyASI PROPERTIES PREFIX "" SUFFIX ".asi"
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
