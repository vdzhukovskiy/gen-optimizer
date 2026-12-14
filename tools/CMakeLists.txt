add_executable(prepare-scenarios prepare_scenarios.cpp)
target_link_libraries(prepare-scenarios PRIVATE GDAL::GDAL core)

add_executable(publish-coverage publish_coverage.cpp)
target_link_libraries(publish-coverage PRIVATE coverage)
