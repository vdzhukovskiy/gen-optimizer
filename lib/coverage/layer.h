#pragma once
#include "geometry.h"

#include <map>
#include <ogrsf_frmts.h>
namespace coverage
{
struct Layer
{
   GDALDatasetUniquePtr dataset;
   OGRLayer *layer;
   std::map<std::string, std::unique_ptr<OGRFeature>> rows;
   std::vector<std::string> keys;
   Geometry geometries;
   Shape shape;
};
Layer readLayer(GEOSContextHandle_t ctx, const std::string &path, const std::string &name,
                const std::string &key, double gap, std::stop_token stop = {});

void writeLayer(GEOSContextHandle_t ctx, const std::string &path, const Layer &input,
                GEOSGeometry *chosen, std::stop_token stop = {});
void compareLayers(const Layer &input, const Layer &output, std::stop_token stop);
} // namespace coverage
