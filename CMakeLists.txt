cmake_minimum_required(VERSION 3.16)
project(qtmclauncher LANGUAGES C CXX)   # C: para third_party/miniz

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

set(SOURCES
    src/main.cpp
    src/core/Http.cpp
    src/core/Http.h
    src/core/ForgeLoader.cpp
    src/core/ForgeLoader.h
    src/models/Loader.h
    src/core/Worker.cpp
    src/core/Worker.h
    src/core/ZipWriter.cpp
    src/core/ZipWriter.h
    src/models/Profile.h
    src/models/Store.cpp
    src/mods/ModManager.cpp
    src/mods/ModManager.h
    src/mods/Modrinth.cpp
    src/mods/Modrinth.h
    src/ui/Dialogs.cpp
    src/ui/Dialogs.h
    src/ui/MainWindow.cpp
    src/ui/MainWindow.h
    src/ui/LogView.cpp
    src/ui/LogView.h
    src/ui/ServerDialog.cpp
    src/ui/ServerDialog.h
    src/ui/Theme.cpp
    src/ui/Theme.h
    src/utils/FileManager.cpp
    src/utils/FileManager.h
    src/utils/JavaFinder.cpp
    src/utils/JavaFinder.h
    src/utils/JsonParser.cpp
    src/utils/JsonParser.h
    src/utils/BugReport.cpp
    src/utils/BugReport.h
    src/utils/Notifier.cpp
    src/utils/Notifier.h
    src/utils/Updater.cpp
    src/utils/Updater.h
    src/utils/Zip.cpp
    src/utils/Zip.h
    third_party/miniz/miniz.c
    src/plugins/PluginManager.cpp
    src/plugins/PluginManager.h
    src/ui/PluginsPage.cpp
    src/ui/PluginsPage.h
)
if(WIN32)
    enable_language(RC)
    list(APPEND SOURCES qtmclauncher.rc)
endif()

# Lua 5.4 para los plugins. Se compila como C++: así sus errores son excepciones y no saltos (longjmp) sobre objetos C++.
file(GLOB LUA_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua/*.c)
set_source_files_properties(${LUA_SOURCES} PROPERTIES LANGUAGE CXX)
list(APPEND SOURCES ${LUA_SOURCES})

add_executable(qtmclauncher ${SOURCES})
target_include_directories(qtmclauncher PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz ${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua)
set_target_properties(qtmclauncher PROPERTIES WIN32_EXECUTABLE ON)
target_link_libraries(qtmclauncher PRIVATE Qt6::Widgets Qt6::Network)

# Datos de la compilación que usa el aviso de actualización (los pasa Install.sh; vacíos en compilaciones manuales).
set(QTMC_COMMIT "" CACHE STRING "Hash del commit del que sale esta compilación")
set(QTMC_CHANNEL "" CACHE STRING "Canal de actualización: stable o nightly")
target_compile_definitions(qtmclauncher PRIVATE QTMC_COMMIT="${QTMC_COMMIT}" QTMC_CHANNEL="${QTMC_CHANNEL}")

option(QTMC_LTO "Link Time Optimization en builds Release" ON)
set(QTMC_PGO "OFF" CACHE STRING "Profile Guided Optimization: OFF, GENERATE o USE (GCC/Clang)")
set_property(CACHE QTMC_PGO PROPERTY STRINGS OFF GENERATE USE)
set(QTMC_PGO_DIR "${CMAKE_SOURCE_DIR}/pgo-data" CACHE PATH "Carpeta de los perfiles PGO")

# Propiedad por configuracion: funciona tambien con generadores multi-config (Visual Studio).
if(QTMC_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT ipo_ok OUTPUT ipo_msg LANGUAGES CXX)
    if(ipo_ok)
        set_property(TARGET qtmclauncher PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    else()
        message(STATUS "LTO no disponible: ${ipo_msg}")
    endif()
endif()

if(NOT WIN32)
    target_link_options(qtmclauncher PRIVATE $<$<CONFIG:Release>:-s>)
endif()

if(NOT QTMC_PGO STREQUAL "OFF")
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        if(QTMC_PGO STREQUAL "GENERATE")
            set(pgo_flags -fprofile-generate=${QTMC_PGO_DIR} -fprofile-update=atomic)
        elseif(QTMC_PGO STREQUAL "USE")
            set(pgo_flags -fprofile-use=${QTMC_PGO_DIR} -fprofile-correction -Wno-missing-profile)
        endif()
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        if(QTMC_PGO STREQUAL "GENERATE")
            set(pgo_flags -fprofile-generate=${QTMC_PGO_DIR})
        elseif(QTMC_PGO STREQUAL "USE")
            set(pgo_flags -fprofile-use=${QTMC_PGO_DIR}/default.profdata)
        endif()
    else()
        message(FATAL_ERROR "QTMC_PGO solo esta configurado para GCC y Clang")
    endif()
    if(NOT pgo_flags)
        message(FATAL_ERROR "QTMC_PGO debe ser OFF, GENERATE o USE")
    endif()
    target_compile_options(qtmclauncher PRIVATE ${pgo_flags})
    target_link_options(qtmclauncher PRIVATE ${pgo_flags})
endif()
