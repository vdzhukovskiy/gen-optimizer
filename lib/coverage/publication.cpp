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
   std::optional<double> upper;
   double ratio;
   long long vertices;
   bool ratio_ok;
   QJsonArray issues;
   bool exceeded = false;
   bool accepted() const
   {
      return ratio_ok && upper && issues.isEmpty();
   }
   QJsonObject json() const
   {
      return {{"deviation_issues", issues},
              {"vertices", vertices},
              {"ratio", ratio},
              {"upper_m", upper ? QJsonValue(*upper) : QJsonValue::Null},
              {"coverage_valid", true},
              {"features_valid", true},
              {"parts_unchanged", true},
              {"exterior_unchanged", true},
              {"neighbors_unchanged", true},
              {"ratio_ok", ratio_ok},
              {"deviation_status", upper ? "measured" : "skipped_ratio"},
              {"deviation_confirmed", upper ? QJsonValue(issues.isEmpty()) : QJsonValue::Null},
              {"accepted", accepted()}};
   }
   bool better(const Score &other) const
   {
      return upper < other.upper || (upper == other.upper && vertices < other.vertices);
   }
};

Score evaluate(const Layer &source, const Shape &candidate, const Profile &profile,
               std::stop_token stop, bool skip_on_ratio = false)
{
   checkTopology(source.shape, candidate);
   const double ratio = double(candidate.vertices) / source.shape.vertices;
   if (skip_on_ratio && ratio > profile.ratio)
      return {std::nullopt, ratio, candidate.vertices, false, {}};
   const auto deviation = measureDeviation(source.shape, candidate, profile.deviation, stop);
   QJsonArray issues;
   bool exceeded = false;
   for (const auto &issue : deviation.issues)
   {
      exceeded |= issue.lower > profile.deviation;
      issues.append(
         QJsonObject{{"id", QString::fromStdString(source.keys.at(issue.index))},
                     {"lower_m", issue.lower},
                     {"upper_m", issue.upper},
                     {"reason", issue.lower > profile.deviation ? "exceeded" : "inconclusive"}});
   }
   return {deviation.upper, ratio, candidate.vertices, ratio <= profile.ratio, issues, exceeded};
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
   Profile profile;
   try
   {
      profile = readProfile(request.profile);
   }
   catch (const std::invalid_argument &error)
   {
      return {Status::InvalidInput, QString::fromUtf8(error.what())};
   }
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
      if (!QFileInfo(request.check_file).isFile())
         throw std::runtime_error("Missing external candidate file");
      const auto external = read(request.check_file, request.check_layer);
      compareLayers(input, external, stop);
      report["attributes_ids_crs_verified"] = true;
      const auto score = evaluate(input, external.shape, profile, stop);
      report["evaluation"] = score.json();
      if (!score.ratio_ok)
         return {Status::NoMatch, "Vertex ratio exceeded. See evaluation."};
      if (!score.accepted())
         return {Status::NoMatch, score.exceeded ? "Displacement exceeded. See evaluation."
                                                 : "Displacement inconclusive. See evaluation."};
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
   // GEOS при нулевом допуске тоже может удалить вершины.
   if (profile.ratio == 1)
   {
      winner = evaluate(input, input.shape, profile, stop);
      auto selected = winner->json();
      selected["candidate"] = "original";
      selected["tolerance_m"] = QJsonValue::Null;
      report["original"] = selected;
   }
   int ratio_failures = 0, exceeded = 0, inconclusive = 0, rejected = 0, errors = 0;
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
         const auto score = evaluate(input, shape, profile, stop, true);
         record = score.json();
         if (!score.ratio_ok)
            ++ratio_failures;
         else if (score.exceeded)
            ++exceeded;
         else if (!score.issues.isEmpty())
            ++inconclusive;
         if (score.accepted() && (!winner || score.better(*winner)))
         {
            best = std::move(geometry);
            winner = score;
            selection = i - 1;
         }
      }
      catch (const InvalidLayer &error)
      {
         ++rejected;
         record["error"] = QString::fromUtf8(error.what());
      }
      catch (const std::runtime_error &error)
      {
         ++errors;
         record["failure_kind"] = "internal_error";
         record["error"] = QString::fromUtf8(error.what());
      }
      if (!record["accepted"].toBool())
      {
         record["accepted"] = false;
         if (!record.contains("failure_kind"))
            record["failure_kind"] = "candidate_rejected";
      }
      record["candidate"] = "simplified";
      record["tolerance_m"] = tolerance;
      record["ms"] = ms(timer);
      trials.append(record);
      if (progress)
         progress(i, count);
   }
   report["search_ms"] = ms(search);
   report["trials"] = trials;
   report["runs"] = trials.size();
   report["calculation_errors"] = errors;
   if (errors == count)
      return {Status::Error,
              QString("Computation failed in all %1 trials. See trials for errors.").arg(count)};
   if (!winner)
      return {Status::NoMatch,
              QString("No confirmed candidate in %1 runs. Ratio exceeded in %2, "
                      "displacement exceeded in %3, inconclusive in %4, invalid geometry in %5, "
                      "computation errors in %6. See trials in report.json.")
                 .arg(count)
                 .arg(ratio_failures)
                 .arg(exceeded)
                 .arg(inconclusive)
                 .arg(rejected)
                 .arg(errors)};
   report["selected"] = selection < 0 ? report.value("original") : trials.at(selection);
   auto *chosen = best ? best.get() : input.geometries.get();
   checkStop(stop);
   try
   {
      writeLayer(ctx, path.toStdString(), input, chosen, stop);
      auto saved = read(path, request.layer);
      compareLayers(input, saved, stop);
      const auto verified = evaluate(input, saved.shape, profile, stop);
      if (!verified.accepted() || verified.upper != winner->upper ||
          verified.vertices != winner->vertices)
         throw std::runtime_error("Readback score changed");
      for (int i = 0; i < static_cast<int>(input.keys.size()); ++i)
      {
         checkStop(stop);
         auto *a = GEOSGetGeometryN_r(ctx, chosen, i),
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
                               .arg(*winner->upper, 0, 'g', 12)};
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
   catch (const InvalidLayer &error)
   {
      result = {Status::InvalidInput, QString::fromUtf8(error.what())};
      if (!request.check_file.isEmpty() && report["input_valid"].toBool())
      {
         report["failure_kind"] = "candidate_rejected";
         report["evaluation"] = QJsonObject{{"accepted", false}, {"error", result.message}};
      }
   }
   catch (const std::exception &error)
   {
      result = {Status::Error, QString::fromUtf8(error.what())};
   }
   if (!report.contains("failure_kind"))
   {
      switch (result.status)
      {
      case Status::InvalidInput:
         report["failure_kind"] = "invalid_input";
         break;
      case Status::NoMatch:
         report["failure_kind"] = "candidate_rejected";
         break;
      case Status::Error:
         report["failure_kind"] = "internal_error";
         break;
      default:
         report["failure_kind"] = QJsonValue::Null;
      }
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
