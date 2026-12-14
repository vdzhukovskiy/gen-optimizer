#include "publication.h"

#include "distance.h"
#include "layer.h"
#include "profile.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <optional>

namespace coverage
{
namespace
{
double ms(const QElapsedTimer &timer)
{
   return timer.nsecsElapsed() / 1e6;
}

struct Score
{
   double upper, ratio;
   long long vertices;
   bool ratio_ok, deviation_confirmed;
   bool accepted() const
   {
      return ratio_ok && deviation_confirmed;
   }
   QJsonObject json() const
   {
      return {{"vertices", vertices},       {"ratio", ratio},
              {"upper_m", upper},           {"coverage_valid", true},
              {"features_valid", true},     {"parts_unchanged", true},
              {"exterior_unchanged", true}, {"neighbors_unchanged", true},
              {"ratio_ok", ratio_ok},       {"deviation_confirmed", deviation_confirmed},
              {"accepted", accepted()}};
   }
   bool better(const Score &other) const
   {
      return upper < other.upper || (upper == other.upper && vertices < other.vertices);
   }
};

Score evaluate(const Shape &source, const Shape &candidate, const Profile &profile,
               std::stop_token stop)
{
   const auto upper = checkShape(source, candidate, stop);
   const double ratio = double(candidate.vertices) / source.vertices;
   return {upper, ratio, candidate.vertices, ratio <= profile.ratio, upper <= profile.deviation};
}

Result process(const Request &request, const QString &path, QJsonObject &report,
               std::stop_token stop, const Progress &progress)
{
   GDALAllRegister();
   Context context;
   auto ctx = context.handle;
   const bool check = !request.check_file.isEmpty();
   report["mode"] = check ? "check" : "search";
   report["geos"] = GEOSversion();
   report["gdal"] = GDALVersionInfo("RELEASE_NAME");
   if (!check)
      report["selection"] = "Minimum symmetric continuous boundary upper bound among confirmed "
                            "trials, then fewer vertices, then first trial";
   const auto profile = readProfile(request.profile);
   report["profile"] = profile.json();
   auto read = [&](const QString &file, const QString &layer)
   {
      return readLayer(ctx, file.toStdString(), layer.toStdString(), request.key.toStdString(),
                       profile.gap_width, stop);
   };
   const auto input = read(request.input, request.layer);
   report["input_valid"] = true;
   report["features"] = qint64(input.keys.size());
   report["vertices_before"] = input.shape.vertices;
   report["neighbor_pairs"] = qint64(input.shape.neighbors.size());
   report["crs"] = QString::fromUtf8(input.layer->GetSpatialRef()->GetName());
   if (check)
   {
      report["check_file"] = request.check_file;
      report["check_layer"] = request.check_layer;
      const auto external = read(request.check_file, request.check_layer);
      compareLayers(input, external, stop);
      report["attributes_ids_crs_verified"] = true;
      const auto score = evaluate(input.shape, external.shape, profile, stop);
      report["evaluation"] = score.json();
      if (!score.accepted())
         return {Status::NoMatch,
                 "External candidate did not meet ratio or confirm displacement. See evaluation."};
      return {Status::Success, "External candidate verified"};
   }
   QElapsedTimer search;
   search.start();
   QJsonArray trials;
   report["algorithm"] = "GEOSCoverageSimplifyVW";
   report["preserve_boundary"] = true;
   Geometry best;
   std::optional<Score> winner;
   int selection = -1;
   int ratio_failures = 0, unconfirmed = 0, errors = 0;
   const int count = profile.max_tolerance == 0 ? 1 : profile.budget;
   for (int i = 1; i <= count; ++i)
   {
      checkStop(stop);
      QElapsedTimer timer;
      timer.start();
      const double tolerance = profile.max_tolerance * (double(i) / count);
      QJsonObject record;
      try
      {
         auto geometry = simplify(ctx, input.geometries.get(), tolerance);
         const auto shape = inspect(ctx, geometry.get(), input.keys, profile.gap_width, stop);
         const auto score = evaluate(input.shape, shape, profile, stop);
         record = score.json();
         if (!score.ratio_ok)
            ++ratio_failures;
         if (!score.deviation_confirmed)
            ++unconfirmed;
         if (score.accepted() && (!winner || score.better(*winner)))
         {
            best = std::move(geometry);
            winner = score;
            selection = i - 1;
         }
      }
      catch (const std::runtime_error &error)
      {
         ++errors;
         record["accepted"] = false;
         record["error"] = QString::fromUtf8(error.what());
      }
      record["tolerance_m"] = tolerance;
      record["ms"] = ms(timer);
      trials.append(record);
      if (progress)
         progress(i, count);
   }
   report["search_ms"] = ms(search);
   report["trials"] = trials;
   report["runs"] = trials.size();
   if (!winner)
      return {Status::NoMatch, QString("No confirmed candidate in %1 runs. Ratio exceeded in %2, "
                                       "deviation unconfirmed in %3, geometry/check errors in %4.")
                                  .arg(count)
                                  .arg(ratio_failures)
                                  .arg(unconfirmed)
                                  .arg(errors)};
   report["selected"] = trials.at(selection);
   checkStop(stop);
   try
   {
      writeLayer(ctx, path.toStdString(), input, best.get(), stop);
      auto saved = read(path, request.layer);
      compareLayers(input, saved, stop);
      const auto verified = evaluate(input.shape, saved.shape, profile, stop);
      if (!verified.accepted() || verified.upper != winner->upper ||
          verified.vertices != winner->vertices)
         throw std::runtime_error("Readback score changed");
      for (int i = 0; i < static_cast<int>(input.keys.size()); ++i)
      {
         checkStop(stop);
         auto *a = GEOSGetGeometryN_r(ctx, best.get(), i),
              *b = GEOSGetGeometryN_r(ctx, saved.geometries.get(), i);
         if (GEOSEqualsIdentical_r(ctx, a, b) != 1)
            throw std::runtime_error("Geometry changed on disk at ID " + input.keys[i]);
      }
      report["readback_verified"] = true;
      report["attributes_ids_crs_verified"] = true;
   }
   catch (const std::exception &error)
   {
      return {Status::Error, QString::fromUtf8(error.what())};
   }
   return {Status::Success, QString("Published %1 features, %2 → %3 vertices, upper bound %4 m")
                               .arg(input.keys.size())
                               .arg(input.shape.vertices)
                               .arg(winner->vertices)
                               .arg(winner->upper, 0, 'g', 12)};
}
} // namespace

Result run(const Request &request, std::stop_token stop, const Progress &progress)
{
   QElapsedTimer timer;
   timer.start();
   const QFileInfo target(request.directory);
   if (request.directory.isEmpty() || target.exists() || target.isSymLink() ||
       !target.dir().exists())
      return {Status::Error, "Expected a new output directory under an existing parent"};
   const QString pattern = target.dir().filePath(".coverage-XXXXXX");
   QTemporaryDir staging(pattern);
   if (!staging.isValid())
      return {Status::Error, staging.errorString()};
   QJsonObject report{{"input", request.input},
                      {"layer", request.layer},
                      {"key", request.key},
                      {"input_valid", false}};
   Result result;
   try
   {
      checkStop(stop);
      result = process(request, staging.filePath("result.gpkg"), report, stop, progress);
      checkStop(stop);
   }
   catch (const Cancelled &)
   {
      return {Status::Cancelled, "Cancelled"};
   }
   catch (const std::exception &error)
   {
      result = {Status::InvalidInput, QString::fromUtf8(error.what())};
   }
   report["processing_ms"] = ms(timer);
   report["exit_code"] = static_cast<int>(result.status);
   report["message"] = result.message;
   // Публикуем каталог целиком. При ошибке оставляем только отчёт.
   QTemporaryDir failure(pattern);
   auto &destination = result.status == Status::Success ? staging : failure;
   if (!destination.isValid())
      return {Status::Error, destination.errorString()};
   QFile file(destination.filePath("report.json"));
   const auto bytes = QJsonDocument(report).toJson();
   if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.flush())
      return {Status::Error, "Cannot write report"};
   file.close();
   if (stop.stop_requested())
      return {Status::Cancelled, "Cancelled"};
   if (!QDir().rename(destination.path(), target.absoluteFilePath()))
      return {Status::Error, "Cannot publish output directory"};
   destination.setAutoRemove(false);
   return result;
}
} // namespace coverage
