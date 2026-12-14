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
   if (!poly)
      throw std::runtime_error("Cannot access polygon at ID " + key);
   const int empty = GEOSisEmpty_r(ctx, poly);
   if (empty == 2)
      throw std::runtime_error("GEOS empty check failed at ID " + key);
   if (empty)
      throw InvalidLayer("Empty part at ID " + key);
   const int holes = GEOSGetNumInteriorRings_r(ctx, poly);
   if (holes < 0)
      throw std::runtime_error("Invalid polygon at ID " + key);
   for (int i = -1; i < holes; ++i)
   {
      const auto *ring =
         i < 0 ? GEOSGetExteriorRing_r(ctx, poly) : GEOSGetInteriorRingN_r(ctx, poly, i);
      const auto *seq = ring ? GEOSGeom_getCoordSeq_r(ctx, ring) : nullptr;
      unsigned n = 0;
      if (!seq || !GEOSCoordSeq_getSize_r(ctx, seq, &n))
         throw std::runtime_error("Cannot read ring at ID " + key);
      if (n < 4)
         throw InvalidLayer("Invalid ring at ID " + key);
      shape.vertices += n;
      Point previous{};
      for (unsigned j = 0; j < n; ++j)
      {
         Point p;
         if (!GEOSCoordSeq_getXY_r(ctx, seq, j, &p[0], &p[1]))
            throw std::runtime_error("Cannot read coordinate at ID " + key);
         if (!std::isfinite(p[0]) || !std::isfinite(p[1]))
            throw InvalidLayer("Invalid coordinate at ID " + key);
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
   if (!collection)
      throw std::runtime_error("GEOS returned no geometry");
   const int type_id = GEOSGeomTypeId_r(ctx, collection);
   const int count = GEOSGetNumGeometries_r(ctx, collection);
   if (type_id < 0 || count < 0)
      throw std::runtime_error("Cannot inspect collection");
   if (type_id != GEOS_GEOMETRYCOLLECTION || count != static_cast<int>(keys.size()))
      throw InvalidLayer("Coverage type or feature count changed");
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
      const int parts = GEOSGetNumGeometries_r(ctx, g);
      if (type < 0 || parts < 0)
         throw std::runtime_error("Cannot inspect ID " + key);
      shape.parts.push_back(parts);
      if (type == GEOS_POLYGON)
         appendPolygon(ctx, g, key, shape);
      else if (type == GEOS_MULTIPOLYGON)
      {
         for (int j = 0; j < parts; ++j)
            appendPolygon(ctx, GEOSGetGeometryN_r(ctx, g, j), key, shape);
      }
      else
         throw InvalidLayer("Non-polygon at ID " + key);
      const int valid = GEOSisValid_r(ctx, g);
      if (valid == 2)
         throw std::runtime_error("GEOS validity check failed at ID " + key);
      if (shape.boundaries.back().empty() || !valid)
      {
         char *reason = GEOSisValidReason_r(ctx, g);
         const std::string message = reason ? reason : "invalid geometry";
         GEOSFree_r(ctx, reason);
         throw InvalidLayer("Invalid ID " + key + ": " + message);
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
   if (valid == 2)
      throw std::runtime_error("GEOS coverage check failed");
   if (valid != 1)
   {
      std::string message = "Invalid coverage (overlap, unmatched edges or narrow gap)";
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
      throw InvalidLayer(message);
   }

   return shape;
}

Geometry simplify(GEOSContextHandle_t ctx, const GEOSGeometry *source, double tolerance)
{
   return Geometry(GEOSCoverageSimplifyVW_r(ctx, source, tolerance, 1), Destroy{ctx});
}
} // namespace coverage
