#pragma once
#include <QJsonObject>
namespace coverage
{
struct Profile
{
   double ratio, deviation;
   int budget;
   double max_tolerance;
   double gap_width;
   QJsonObject json() const;
};
Profile parseProfile(QJsonObject obj);
Profile readProfile(const QString &path);
} // namespace coverage
