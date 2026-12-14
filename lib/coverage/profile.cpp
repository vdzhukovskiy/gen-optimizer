#include "profile.h"

#include <QFile>
#include <QJsonDocument>
#include <cmath>
#include <stdexcept>

namespace coverage
{
QJsonObject Profile::json() const
{
   return {{"max_ratio", ratio},
           {"max_deviation_m", deviation},
           {"budget", budget},
           {"max_tolerance_m", max_tolerance},
           {"gap_width_m", gap_width}};
}

Profile readProfile(const QString &path)
{
   QFile file(path);
   if (!file.open(QIODevice::ReadOnly))
      throw std::invalid_argument("Cannot open profile");
   QJsonParseError error;
   const auto doc = QJsonDocument::fromJson(file.readAll(), &error);
   if (!doc.isObject())
      throw std::invalid_argument("Expected JSON profile object: " +
                                  error.errorString().toStdString());
   return parseProfile(doc.object());
}

Profile parseProfile(QJsonObject obj)
{
   auto number = [&](const QString &field, bool allow_zero = false)
   {
      const auto value = obj.take(field).toDouble(-1);
      if (!std::isfinite(value) || value < 0 || (!allow_zero && value == 0))
         throw std::invalid_argument("Invalid or missing " + field.toStdString());
      return value;
   };
   const auto ratio = number("max_ratio"), deviation = number("max_deviation_m", true);
   const int budget = obj.take("budget").toInt();
   if (ratio > 1 || budget < 1 || budget > 10000)
      throw std::invalid_argument("Require max_ratio <= 1 and integer budget 1..10000");
   const double maximum =
      obj.contains("max_tolerance_m") ? number("max_tolerance_m", true) : deviation;
   const double gap = obj.contains("gap_width_m") ? number("gap_width_m", true) : 0;
   if (!obj.isEmpty())
      throw std::invalid_argument("Unknown profile field: " + obj.keys().first().toStdString());
   return {ratio, deviation, budget, maximum, gap};
}
} // namespace coverage
