cmake_minimum_required(VERSION 3.25)
project(MyASI LANGUAGES CXX)
find_package(SunwardSDK 0.4.15 CONFIG REQUIRED)
sunward_add_plugin(MyASI SOURCES ../sdk_plugin.cpp)
