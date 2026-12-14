#include "geometry.h"

#include <cmath>
#include <cstdio>
#include <map>
#include <stdexcept>

namespace coverage
{
Context::Context()
{
   if (!handle)
      throw std::runtime_error("GEOS initialization failed");
   GEOSContext_setErrorMessageHandler_r(
      handle, [](const char *msg, void *) { std::fprintf(stderr, "GEOS: %s\n", msg); }, nullptr);
}

namespace
{
void appendPolygon(GEOSContextHandle_t ctx, const GEOSGeometry *poly, const std::string &key,
                   Shape &shape)
{
   if (!poly || GEOSisEmpty_r(ctx, poly) != 0)
      throw std::runtime_error("Empty part at ID " + key);
   const int holes = GEOSGetNumInteriorRings_r(ctx, poly);
   if (holes < 0)
      throw std::runtime_error("Invalid polygon at ID " + key);
   for (int i = -1; i < holes; ++i)
   {
      const auto *ring =
         i < 0 ? GEOSGetExteriorRing_r(ctx, poly) : GEOSGetInteriorRingN_r(ctx, poly, i);
      const auto *seq = ring ? GEOSGeom_getCoordSeq_r(ctx, ring) : nullptr;
      unsigned n = 0;
      if (!seq || !GEOSCoordSeq_getSize_r(ctx, seq, &n) || n < 4)
         throw std::runtime_error("Invalid ring at ID " + key);
      shape.vertices += n;
      Point previous{};
      for (unsigned j = 0; j < n; ++j)
      {
         Point p;
         if (!GEOSCoordSeq_getXY_r(ctx, seq, j, &p[0], &p[1]) || !std::isfinite(p[0]) ||
             !std::isfinite(p[1]))
            throw std::runtime_error("Invalid coordinate at ID " + key);
         if (j > 0 && previous != p)
            shape.boundaries.back().push_back(previous < p ? Edge{previous, p} : Edge{p, previous});
         previous = p;
      }
   }
}
} // namespace
Shape inspect(GEOSContextHandle_t ctx, const GEOSGeometry *collection,
              const std::vector<std::string> &keys, double gap, std::stop_token stop)
{
   if (!collection || GEOSGeomTypeId_r(ctx, collection) != GEOS_GEOMETRYCOLLECTION ||
       GEOSGetNumGeometries_r(ctx, collection) != static_cast<int>(keys.size()))
      throw std::runtime_error(
         "Coverage operation failed or feature count changed: " +
         std::to_string(collection ? GEOSGetNumGeometries_r(ctx, collection) : -1) + " type " +
         std::to_string(collection ? GEOSGeomTypeId_r(ctx, collection) : -1));
   Shape shape;
   // После взаимного погашения общих рёбер остаются все границы
   // территории, включая отверстия, с владельцами по стабильным ключам.
   auto &owners = shape.exterior;
   for (int i = 0; i < static_cast<int>(keys.size()); ++i)
   {
      checkStop(stop);
      const auto *g = GEOSGetGeometryN_r(ctx, collection, i);
      const auto &key = keys[i];
      shape.boundaries.emplace_back();
      const auto type = GEOSGeomTypeId_r(ctx, g);
      shape.parts.push_back(GEOSGetNumGeometries_r(ctx, g));
      if (type == GEOS_POLYGON)
         appendPolygon(ctx, g, key, shape);
      else if (type == GEOS_MULTIPOLYGON)
      {
         for (int j = 0; j < GEOSGetNumGeometries_r(ctx, g); ++j)
            appendPolygon(ctx, GEOSGetGeometryN_r(ctx, g, j), key, shape);
      }
      else
         throw std::runtime_error("Non-polygon at ID " + key);
      if (shape.boundaries.back().empty() || GEOSisValid_r(ctx, g) != 1)
      {
         char *reason = GEOSisValidReason_r(ctx, g);
         const std::string message = reason ? reason : "invalid geometry";
         GEOSFree_r(ctx, reason);
         throw std::runtime_error("Invalid ID " + key + ": " + message);
      }
      for (const auto &edge : shape.boundaries.back())
      {
         auto [it, inserted] = owners.emplace(edge, i);
         if (!inserted)
         {
            shape.neighbors.emplace(it->second, i);
            owners.erase(it);
         }
      }
   }

   GEOSGeometry *raw = nullptr;
   const int valid = GEOSCoverageIsValid_r(ctx, collection, gap, &raw);
   Geometry errors(raw, Destroy{ctx});
   if (valid != 1)
   {
      std::string message = valid == 0 ? "Invalid coverage (overlap, unmatched edges or narrow gap)"
                                       : "Coverage check failed";
      if (errors)
      {
         for (int i = 0; i < GEOSGetNumGeometries_r(ctx, raw) && i < static_cast<int>(keys.size());
              ++i)
            if (!GEOSisEmpty_r(ctx, GEOSGetGeometryN_r(ctx, raw, i)))
            {
               message += " ID " + keys[i];
               if (message.size() > 1000)
               {
                  message += " ...";
                  break;
               }
            }
      }
      throw std::runtime_error(message);
   }

   return shape;
}

Geometry simplify(GEOSContextHandle_t ctx, const GEOSGeometry *source, double tolerance)
{
   return Geometry(GEOSCoverageSimplifyVW_r(ctx, source, tolerance, 1), Destroy{ctx});
}
} // namespace coverage
