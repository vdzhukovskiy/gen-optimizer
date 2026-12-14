#include "profile.h"
#include "publication.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QTextStream>

int main(int argc, char **argv)
{
   QCoreApplication app(argc, argv);
   const auto args = app.arguments();
   if (args.value(1) == "--save-profile")
   {
      if (args.size() < 6 || args.size() > 8)
      {
         QTextStream(stderr) << "Usage: publish-coverage --save-profile NEW.json MAX_RATIO "
                                "MAX_DEVIATION_M BUDGET [MAX_TOLERANCE_M [GAP_WIDTH_M]]\n";
         return 2;
      }
      const QStringList names = {"max_ratio", "max_deviation_m", "budget", "max_tolerance_m",
                                 "gap_width_m"};
      QJsonObject obj;
      for (int i = 3; i < args.size(); ++i)
      {
         bool ok = false;
         const auto value = args[i].toDouble(&ok);
         if (!ok)
         {
            QTextStream(stderr) << "Invalid number: " << args[i] << Qt::endl;
            return 2;
         }
         obj[names.at(i - 3)] = value;
      }
      try
      {
         const auto bytes = QJsonDocument(coverage::parseProfile(obj).json()).toJson();
         QFile file(args[2]);
         if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
             file.write(bytes) != bytes.size() || !file.flush())
         {
            QTextStream(stderr) << file.errorString() << Qt::endl;
            return 4;
         }
         return 0;
      }
      catch (const std::exception &error)
      {
         QTextStream(stderr) << error.what() << Qt::endl;
         return 2;
      }
   }
   if (args.size() != 6 &&
       !(args.size() == 9 && args[6] == "--check" && !args[7].isEmpty() && !args[8].isEmpty()))
   {
      QTextStream(stderr) << "Usage: publish-coverage INPUT.gpkg LAYER ID_FIELD PROFILE.json "
                             "NEW_DIR [--check OTHER.gpkg OTHER_LAYER]\n";
      return 2;
   }
   const auto result =
      coverage::run({args[1], args[2], args[3], args[4], args[5], args.value(7), args.value(8)});
   QTextStream(result.status == coverage::Status::Success ? stdout : stderr)
      << result.message << Qt::endl;
   return static_cast<int>(result.status);
}
