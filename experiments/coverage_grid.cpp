// Reference experiment: one process, one input, exhaustive GEOS grid, one write.
// Share the validation primitives with the publisher, but run an independent search.
#include "distance.h"
#include "layer.h"
#include "profile.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <iostream>
#include <optional>
#include <utility>

namespace
{
using namespace coverage;
QJsonObject sweep(const char *file, const char *layer, const char *key, const Profile &p,
                  const QString &output)
{
   Context context;
   auto ctx = context.handle;
   auto input = readLayer(ctx, file, layer, key, p.gap_width);
   const int count = p.max_tolerance == 0 ? 1 : p.budget;
   Geometry best;
   std::optional<std::pair<double, long long>> minimum;
   QJsonObject selected;
   QJsonArray trials;
   auto evaluate = [&](const Shape &shape)
   {
      checkTopology(input.shape, shape);
      const auto deviation = measureDeviation(input.shape, shape, p.deviation);
      const double ratio = double(shape.vertices) / input.shape.vertices;
      return QJsonObject{{"vertices", shape.vertices},
                         {"upper_m", deviation.upper},
                         {"ratio", ratio},
                         {"accepted", ratio <= p.ratio && deviation.upper <= p.deviation}};
   };
   if (p.ratio == 1)
   {
      selected = evaluate(input.shape);
      selected["tolerance_m"] = QJsonValue::Null;
      minimum = std::pair{0., input.shape.vertices};
   }
   for (int i = 1; i <= count; ++i)
   {
      const auto t = p.max_tolerance * (double(i) / count);
      Geometry current(GEOSCoverageSimplifyVW_r(ctx, input.geometries.get(), t, 1), Destroy{ctx});
      QJsonObject trial;
      try
      {
         const auto shape = inspect(ctx, current.get(), input.keys, p.gap_width);
         trial = evaluate(shape);
         trial["tolerance_m"] = t;
         const auto score = std::pair{trial["upper_m"].toDouble(), shape.vertices};
         if (trial["accepted"].toBool() && (!minimum || score < *minimum))
         {
            minimum = score;
            selected = trial;
            best = std::move(current);
         }
      }
      catch (const InvalidLayer &error)
      {
         trial = {
            {"tolerance_m", t}, {"accepted", false}, {"error", QString::fromUtf8(error.what())}};
      }
      trials.append(trial);
   }
   QJsonObject report{{"trials", trials},
                      {"vertices_before", input.shape.vertices},
                      {"features", qint64(input.keys.size())},
                      {"profile", p.json()},
                      {"geos", GEOSversion()},
                      {"gdal", GDALVersionInfo("RELEASE_NAME")}};
   if (!minimum)
   {
      report["exit_code"] = 3;
      report["failure_kind"] = "candidate_rejected";
      return report;
   }
   auto *winner = best ? best.get() : input.geometries.get();
   writeLayer(ctx, output.toStdString(), input, winner);
   auto saved = readLayer(ctx, output.toStdString(), layer, key, p.gap_width);
   compareLayers(input, saved, {});
   auto verified = evaluate(saved.shape);
   if (!verified["accepted"].toBool() || saved.shape.vertices != minimum->second ||
       verified["upper_m"].toDouble() != minimum->first ||
       GEOSEqualsIdentical_r(ctx, winner, saved.geometries.get()) != 1)
      throw std::runtime_error("GEOS grid readback mismatch");
   report["readback_verified"] = true;
   report["selected"] = selected;
   report["exit_code"] = 0;
   return report;
}
} // namespace

int main(int argc, char **argv)
{
   if (argc != 6)
   {
      std::cerr << "coverage-grid input.gpkg layer key profile.json new-directory\n";
      return 2;
   }
   try
   {
      GDALAllRegister();
      const QFileInfo target(argv[5]);
      QTemporaryDir tmp(target.dir().filePath(".grid-XXXXXX"));
      if (!tmp.isValid() || target.exists() || target.isSymLink())
         throw std::runtime_error("Expected a new output directory");
      const auto report = sweep(argv[1], argv[2], argv[3], coverage::readProfile(argv[4]),
                                tmp.filePath("result.gpkg"));
      QFile file(tmp.filePath("report.json"));
      const auto bytes = QJsonDocument(report).toJson();
      if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.flush())
         throw std::runtime_error("Cannot write grid report");
      file.close();
      if (!QDir().rename(tmp.path(), target.absoluteFilePath()))
         throw std::runtime_error("Cannot publish grid output");
      tmp.setAutoRemove(false);
      return report["exit_code"].toInt();
   }
   catch (const std::exception &error)
   {
      std::cerr << error.what() << '\n';
      return 4;
   }
}
