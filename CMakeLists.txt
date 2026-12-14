cmake_minimum_required(VERSION 3.16)

project(gen-optimizer VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(GDAL 3.6 REQUIRED)
find_package(GEOS 3.12 CONFIG REQUIRED)

add_subdirectory(lib)
add_subdirectory(tools)

add_library(optimizer-ui STATIC
    mainwindow.cpp
    mainwindow.h
    app/panels/publication_dialog.cpp
    app/panels/publication_dialog.h
    app/panels/data_panel.cpp
    app/panels/data_panel.h
    app/panels/algorithm_panel.cpp
    app/panels/algorithm_panel.h
    app/panels/status_panel.cpp
    app/panels/status_panel.h
)
set_target_properties(optimizer-ui PROPERTIES AUTOMOC ON)
target_include_directories(optimizer-ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(optimizer-ui
    PUBLIC Qt6::Widgets core map-renderer::map-renderer
    PRIVATE coverage
)

add_executable(gen-optimizer main.cpp)
target_link_libraries(gen-optimizer PRIVATE optimizer-ui)

option(GEN_OPTIMIZER_BUILD_TESTS "Build project tests" OFF)
if(GEN_OPTIMIZER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# Standalone reference sweep, built only on explicit request.
add_executable(coverage-grid EXCLUDE_FROM_ALL experiments/coverage_grid.cpp)
target_link_libraries(coverage-grid PRIVATE coverage GDAL::GDAL GEOS::geos_c)
