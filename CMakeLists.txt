cmake_minimum_required(VERSION 3.16)
project(qtmclauncher LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

set(SOURCES main.cpp)
if(WIN32)
    enable_language(RC)
    list(APPEND SOURCES qtmclauncher.rc)
endif()

add_executable(qtmclauncher ${SOURCES})
set_target_properties(qtmclauncher PROPERTIES WIN32_EXECUTABLE ON)
target_link_libraries(qtmclauncher PRIVATE Qt6::Widgets Qt6::Network)

if(CMAKE_BUILD_TYPE STREQUAL "Release")
    include(CheckIPOSupported)
    check_ipo_supported(RESULT ipo_ok)
    if(ipo_ok)
        set_property(TARGET qtmclauncher PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
    endif()
    if(NOT WIN32)
        target_link_options(qtmclauncher PRIVATE -s)
    endif()
endif()

