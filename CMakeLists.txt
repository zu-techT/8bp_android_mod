cmake_minimum_required(VERSION 3.22.1)
project(8bp_mod LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(8bp_mod SHARED
    src/main.cpp
)

target_include_directories(8bp_mod PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

find_library(log-lib log)
find_library(android-lib android)
find_library(egl-lib EGL)
find_library(gles2-lib GLESv2)

target_link_libraries(8bp_mod
    ${log-lib}
    ${android-lib}
    ${egl-lib}
    ${gles2-lib}
)
