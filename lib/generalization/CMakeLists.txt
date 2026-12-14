add_library(generalization STATIC
    include/generalization/cancellation.h
    src/algorithm.cpp
    src/detail/geometry_ops.cpp
    src/detail/param_utils.cpp
    src/algorithms/douglas_peucker.cpp
    src/algorithms/visvalingam_whyatt.cpp
    src/algorithms/li_openshaw.cpp
)

target_include_directories(generalization PUBLIC include)
target_link_libraries(generalization PUBLIC geometry-importer)
