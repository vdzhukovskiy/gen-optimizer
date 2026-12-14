#include "layer.h"

#include <QString>
#include <stdexcept>
namespace coverage
{
Layer readLayer(GEOSContextHandle_t ctx, const std::string &path, const std::string &name,
                const std::string &key, double gap, std::stop_token stop)
{
   const char *drivers[] = {"GPKG", nullptr};
   Layer data;
   data.dataset.reset(static_cast<GDALDataset *>(
      GDALOpenEx(path.c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, drivers, nullptr, nullptr)));
   if (!data.dataset)
      throw InvalidLayer("Cannot open input GeoPackage: " + path);
   data.layer = data.dataset->GetLayerByName(name.c_str());
   if (!data.layer || name != data.layer->GetName())
      throw InvalidLayer("Missing layer: " + name);
   auto *srs = data.layer->GetSpatialRef();
   if (!srs || !srs->IsProjected() || srs->GetLinearUnits() != 1.0 ||
       srs->Validate() != OGRERR_NONE)
      throw InvalidLayer("Expected projected CRS in metres");
   auto *def = data.layer->GetLayerDefn();
   const auto type = def->GetGeomType();
   if (type != wkbPolygon && type != wkbMultiPolygon && type != wkbUnknown)
      throw InvalidLayer("Expected 2D Polygon or MultiPolygon layer");
   const int index = def->GetFieldIndex(key.c_str());
   if (index < 0 || key != def->GetFieldDefn(index)->GetNameRef())
      throw InvalidLayer("Missing ID field: " + key);
   const auto field = def->GetFieldDefn(index)->GetType();
   if (field != OFTInteger && field != OFTInteger64 && field != OFTString)
      throw InvalidLayer("ID must be integer or text");
   data.layer->ResetReading();
   while (true)
   {
      checkStop(stop);
      CPLErrorReset();
      std::unique_ptr<OGRFeature> feature(data.layer->GetNextFeature());
      if (!feature)
      {
         if (CPLGetLastErrorType() >= CE_Failure)
            throw InvalidLayer(CPLGetLastErrorMsg());
         break;
      }
      const std::string id =
         feature->IsFieldSetAndNotNull(index) ? feature->GetFieldAsString(index) : "";
      if (QString::fromStdString(id).trimmed().isEmpty())
         throw InvalidLayer("Missing ID at FID " + std::to_string(feature->GetFID()));
      const auto *geom = feature->GetGeometryRef();
      if (!geom || geom->IsEmpty() ||
          (geom->getGeometryType() != wkbPolygon && geom->getGeometryType() != wkbMultiPolygon) ||
          (type != wkbUnknown && type != geom->getGeometryType()))
         throw InvalidLayer("Empty or unexpected geometry at ID " + id);
      if (!data.rows.emplace(id, std::move(feature)).second)
         throw InvalidLayer("Duplicate ID " + id);
   }
   if (data.rows.empty())
      throw InvalidLayer("Layer is empty");
   OGRGeometryCollection collection;
   for (const auto &[id, row] : data.rows)
   {
      checkStop(stop);
      data.keys.push_back(id);
      if (collection.addGeometry(row->GetGeometryRef()) != OGRERR_NONE)
         throw std::runtime_error("Cannot collect ID " + id);
   }
   // GDAL exportToGEOS разворачивает вложенные MultiPolygon в GeometryCollection.
   // Передача через WKB сохраняет структуру и порядок ключей.
   std::vector<unsigned char> wkb(collection.WkbSize());
   if (collection.exportToWkb(wkbNDR, wkb.data()) != OGRERR_NONE)
      throw std::runtime_error("Cannot encode layer");
   data.geometries = Geometry(GEOSGeomFromWKB_buf_r(ctx, wkb.data(), wkb.size()), Destroy{ctx});
   if (!data.geometries)
      throw InvalidLayer("Cannot decode layer geometry");
   data.shape = inspect(ctx, data.geometries.get(), data.keys, gap, stop);
   return data;
}
} // namespace coverage
