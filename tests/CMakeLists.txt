add_executable(cancellation-checks cancellation_checks.cpp)
target_link_libraries(cancellation-checks PRIVATE optimizer-ui)
add_test(NAME cancellation-checks COMMAND cancellation-checks)

add_executable(metrics-checks metrics_checks.cpp)
target_link_libraries(metrics-checks PRIVATE core)
add_test(NAME metrics-checks COMMAND metrics-checks)

add_executable(scenario-checks scenario_checks.cpp)
target_link_libraries(scenario-checks PRIVATE core GDAL::GDAL)
add_dependencies(scenario-checks prepare-scenarios)
add_test(NAME scenario-checks COMMAND scenario-checks $<TARGET_FILE:prepare-scenarios>)

add_executable(scenario-config-checks scenario_config_checks.cpp)
target_link_libraries(scenario-config-checks PRIVATE core)
add_test(NAME scenario-config-checks COMMAND scenario-config-checks)

add_executable(run-history-checks run_history_checks.cpp)
target_link_libraries(run-history-checks PRIVATE core)
add_test(NAME run-history-checks COMMAND run-history-checks)

add_executable(coverage-checks coverage_checks.cpp)
target_link_libraries(coverage-checks PRIVATE optimizer-ui coverage GDAL::GDAL GEOS::geos_c)
add_dependencies(coverage-checks publish-coverage)
add_test(NAME coverage-checks COMMAND coverage-checks $<TARGET_FILE:publish-coverage>)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME comparison-checks COMMAND ${Python3_EXECUTABLE} -B
        ${CMAKE_CURRENT_SOURCE_DIR}/compare_vermont_checks.py)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(coverage-checks PRIVATE "LINKER:--wrap=GEOSCoverageSimplifyVW_r")
    target_compile_definitions(coverage-checks PRIVATE TEST_GEOS_FAILURE)
endif()

set_tests_properties(cancellation-checks coverage-checks PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
get_property(project_tests DIRECTORY PROPERTY TESTS)
set_tests_properties(${project_tests} PROPERTIES TIMEOUT 60)
