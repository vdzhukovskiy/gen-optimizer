#pragma once
#include <array>
#include <geos_c.h>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <vector>

namespace coverage
{
// Ошибки содержимого слоя отличаются от сбоев вычисления GEOS/GDAL.
struct InvalidLayer : std::runtime_error
{
   using std::runtime_error::runtime_error;
};
struct Cancelled
{
};
inline void checkStop(std::stop_token stop)
{
   if (stop.stop_requested())
      throw Cancelled{};
}
using Point = std::array<double, 2>;
using Edge = std::array<Point, 2>;
using Boundary = std::vector<Edge>;
struct Shape
{
   std::vector<Boundary> boundaries;
   std::map<Edge, int> exterior;
   std::vector<int> parts;
   std::set<std::pair<int, int>> neighbors;
   long long vertices = 0;
};
struct Context
{
   GEOSContextHandle_t handle = GEOS_init_r();
   Context();
   Context(const Context &) = delete;
   Context &operator=(const Context &) = delete;
   ~Context()
   {
      GEOS_finish_r(handle);
   }
};
struct Destroy
{
   GEOSContextHandle_t handle;
   void operator()(GEOSGeometry *g) const
   {
      GEOSGeom_destroy_r(handle, g);
   }
};
using Geometry = std::unique_ptr<GEOSGeometry, Destroy>;
Geometry simplify(GEOSContextHandle_t ctx, const GEOSGeometry *source, double tolerance);
Shape inspect(GEOSContextHandle_t ctx, const GEOSGeometry *collection,
              const std::vector<std::string> &keys, double gap, std::stop_token stop = {});
} // namespace coverage
