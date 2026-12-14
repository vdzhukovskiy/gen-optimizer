#include "layer.h"

#include <cpl_string.h>
#include <cstring>
#include <stdexcept>

namespace coverage
{
namespace
{
bool sameValue(const OGRFeature &a, const OGRFeature &b, int i)
{
   if (a.IsFieldSet(i) != b.IsFieldSet(i) || a.IsFieldNull(i) != b.IsFieldNull(i))
      return false;
   if (!a.IsFieldSetAndNotNull(i))
      return true;
   const auto &x = *a.GetRawFieldRef(i), &y = *b.GetRawFieldRef(i);
   switch (a.GetFieldDefnRef(i)->GetType())
   {
   case OFTInteger:
      return x.Integer == y.Integer;
   case OFTInteger64:
      return x.Integer64 == y.Integer64;
   case OFTReal:
      return x.Real == y.Real;
   case OFTString:
      return std::strcmp(x.String, y.String) == 0;
   case OFTBinary:
      return x.Binary.nCount == y.Binary.nCount &&
             (x.Binary.nCount == 0 ||
              std::memcmp(x.Binary.paData, y.Binary.paData, x.Binary.nCount) == 0);
   case OFTDate:
   case OFTDateTime:
      return x.Date.Year == y.Date.Year && x.Date.Month == y.Date.Month &&
             x.Date.Day == y.Date.Day && x.Date.Hour == y.Date.Hour &&
             x.Date.Minute == y.Date.Minute && x.Date.Second == y.Date.Second &&
             x.Date.TZFlag == y.Date.TZFlag;
   default:
      throw std::runtime_error("Unsupported GeoPackage attribute type");
   }
}
} // namespace
void compareLayers(const Layer &input, const Layer &output, std::stop_token stop)
{
   if (input.keys != output.keys)
      throw std::runtime_error("ID set changed");
   if (!input.layer->GetSpatialRef()->IsSame(output.layer->GetSpatialRef()))
      throw std::runtime_error("CRS changed");
   auto *a = input.layer->GetLayerDefn(), *b = output.layer->GetLayerDefn();
   if (a->GetFieldCount() != b->GetFieldCount() || a->GetGeomType() != b->GetGeomType())
      throw std::runtime_error("Schema changed");
   for (int i = 0; i < a->GetFieldCount(); ++i)
   {
      const auto *x = a->GetFieldDefn(i), *y = b->GetFieldDefn(i);
      if (std::strcmp(x->GetNameRef(), y->GetNameRef()) || x->GetType() != y->GetType() ||
          x->GetSubType() != y->GetSubType())
         throw std::runtime_error("Field name or type changed: " + std::string(x->GetNameRef()));
   }
   for (const auto &[id, row] : input.rows)
   {
      checkStop(stop);
      const auto &other = *output.rows.at(id);
      if (row->GetFID() != other.GetFID() ||
          row->GetGeometryRef()->getGeometryType() != other.GetGeometryRef()->getGeometryType())
         throw std::runtime_error("FID or geometry type changed at ID " + id);
      for (int i = 0; i < a->GetFieldCount(); ++i)
         if (!sameValue(*row, other, i))
            throw std::runtime_error("Attribute changed at ID " + id + " field " +
                                     a->GetFieldDefn(i)->GetNameRef());
   }
}

void writeLayer(GEOSContextHandle_t ctx, const std::string &path, const Layer &input,
                GEOSGeometry *chosen, std::stop_token stop)
{
   auto *driver = GetGDALDriverManager()->GetDriverByName("GPKG");
   GDALDatasetUniquePtr output(driver->Create(path.c_str(), 0, 0, 0, GDT_Unknown, nullptr));
   if (!output)
      throw std::runtime_error("Cannot create output GeoPackage");
   auto *src = input.layer;
   CPLStringList options;
   options.SetNameValue("FID", src->GetFIDColumn());
   options.SetNameValue("GEOMETRY_NAME", src->GetGeometryColumn());
   auto *layer =
      output->CreateLayer(src->GetName(), src->GetSpatialRef(), src->GetGeomType(), options.List());
   if (!layer)
      throw std::runtime_error("Cannot create output layer");
   auto *def = src->GetLayerDefn();
   for (int i = 0; i < def->GetFieldCount(); ++i)
   {
      OGRFieldDefn field(def->GetFieldDefn(i));
      if (layer->CreateField(&field, FALSE) != OGRERR_NONE)
         throw std::runtime_error("Cannot create field " + std::string(field.GetNameRef()));
   }
   std::unique_ptr<OGRGeometry> result(OGRGeometryFactory::createFromGEOS(ctx, chosen));
   if (!result || result->getGeometryType() != wkbGeometryCollection ||
       result->toGeometryCollection()->getNumGeometries() != static_cast<int>(input.keys.size()))
      throw std::runtime_error("Cannot decode GEOS result");
   if (layer->StartTransaction() != OGRERR_NONE)
      throw std::runtime_error("Cannot start transaction");
   int index = 0;
   for (const auto &[key, row] : input.rows)
   {
      checkStop(stop);
      OGRFeature feature(layer->GetLayerDefn());
      for (int i = 0; i < def->GetFieldCount(); ++i)
         feature.SetField(i, row->GetRawFieldRef(i));
      feature.SetFID(row->GetFID());
      const auto *g = result->toGeometryCollection()->getGeometryRef(index++);
      auto type = row->GetGeometryRef()->getGeometryType();
      if (!g || type != g->getGeometryType() || feature.SetGeometry(g) != OGRERR_NONE ||
          layer->CreateFeature(&feature) != OGRERR_NONE)
         throw std::runtime_error("Cannot write ID " + key);
   }
   if (layer->CommitTransaction() != OGRERR_NONE)
      throw std::runtime_error("Output commit failed");
   CPLErrorReset();
   output.reset();
   if (CPLGetLastErrorType() >= CE_Failure)
      throw std::runtime_error("Closing output failed");
}
} // namespace coverage
