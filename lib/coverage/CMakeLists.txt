find_package(Boost REQUIRED)
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_LIBRARIES GEOS::geos_c)
check_cxx_source_compiles("
#include <geos_c.h>
int main() {
   auto ctx = GEOS_init_r();
   auto g = GEOSCoverageSimplifyVW_r(ctx, nullptr, 1, 1);
   return GEOSCoverageIsValid_r(ctx, g, 0, nullptr);
}" HAVE_GEOS_COVERAGE)
if(NOT HAVE_GEOS_COVERAGE)
    message(FATAL_ERROR "GEOS C API with coverage validation and simplification is required")
endif()

add_library(coverage STATIC publication.cpp export.cpp distance.cpp layer.cpp geometry.cpp profile.cpp)
target_include_directories(coverage PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(coverage PUBLIC Qt6::Core PRIVATE GDAL::GDAL GEOS::geos_c Boost::headers)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(distance.cpp PROPERTIES COMPILE_OPTIONS "-frounding-math;-ffp-contract=off")
endif()
