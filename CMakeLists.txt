cmake_minimum_required(VERSION 3.16)

project(CMakeBuilder VERSION 0.8.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.3 REQUIRED COMPONENTS Core Widgets)

if(MSVC)
    add_compile_options(/W4 /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# Project model, file search, generator and checks. No GUI, so it is easy to test.
add_library(cmb_core STATIC
    include/core/Build.h
    include/core/CMakeFileWriter.h
    include/core/Generator.h
    include/core/Guide.h
    include/core/Importer.h
    include/core/Packages.h
    include/core/Presets.h
    include/core/ProcessRunner.h
    include/core/Project.h
    include/core/Scanner.h
    include/core/Validator.h
    src/core/Build.cpp
    src/core/CMakeFileWriter.cpp
    src/core/Generator.cpp
    src/core/Guide.cpp
    src/core/Importer.cpp
    src/core/Packages.cpp
    src/core/Presets.cpp
    src/core/ProcessRunner.cpp
    src/core/Project.cpp
    src/core/Scanner.cpp
    src/core/Validator.cpp
)
target_include_directories(cmb_core PUBLIC include)
target_link_libraries(cmb_core PUBLIC Qt6::Core)

add_library(cmb_gui STATIC
    include/gui/BuildPage.h
    include/gui/CMakeHighlighter.h
    include/gui/FilesPage.h
    include/gui/GuidePage.h
    include/gui/LibrariesPage.h
    include/gui/MainWindow.h
    include/gui/ProjectPage.h
    include/gui/TargetsPage.h
    include/gui/Widgets.h
    src/gui/BuildPage.cpp
    src/gui/CMakeHighlighter.cpp
    src/gui/FilesPage.cpp
    src/gui/GuidePage.cpp
    src/gui/LibrariesPage.cpp
    src/gui/MainWindow.cpp
    src/gui/ProjectPage.cpp
    src/gui/TargetsPage.cpp
    src/gui/Widgets.cpp
)
target_link_libraries(cmb_gui PUBLIC cmb_core Qt6::Widgets)

add_executable(cmake-builder src/main.cpp)
target_compile_definitions(cmake-builder PRIVATE APP_VERSION="${PROJECT_VERSION}")
target_link_libraries(cmake-builder PRIVATE cmb_gui)
# No console window behind the app on Windows.
set_target_properties(cmake-builder PROPERTIES WIN32_EXECUTABLE ON)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 COMPONENTS Test)
    if(Qt6Test_FOUND)
        add_subdirectory(tests)
    endif()
endif()
