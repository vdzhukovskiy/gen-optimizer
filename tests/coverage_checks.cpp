#include "app/panels/publication_dialog.h"
#include "distance.h"
#include "layer.h"
#include "publication.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThread>
#include <iostream>

namespace
{
void require(bool ok, const char *message)
{
   if (!ok)
      throw std::runtime_error(message);
}
QByteArray contents(QString path)
{
   QFile file(path);
   require(file.open(QIODevice::ReadOnly), "read file");
   return file.readAll();
}
void write(QString path, QByteArray bytes)
{
   QFile file(path);
   require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(), "write profile");
}
void fixture(QString path, QString mode)
{
   GDALDatasetUniquePtr dataset(GetGDALDriverManager()->GetDriverByName("GPKG")->Create(
      path.toUtf8(), 0, 0, 0, GDT_Unknown, nullptr));
   OGRSpatialReference crs;
   crs.importFromEPSG(mode == "degree" ? 4326 : 32632);
   const bool multi = mode == "multi";
   auto *layer =
      dataset->CreateLayer("districts", &crs, multi ? wkbMultiPolygon : wkbPolygon, nullptr);
   for (auto [name, type] :
        std::initializer_list<std::pair<const char *, OGRFieldType>>{{"code", OFTString},
                                                                     {"population", OFTInteger64},
                                                                     {"index_value", OFTReal},
                                                                     {"label", OFTString},
                                                                     {"date", OFTDate},
                                                                     {"payload", OFTBinary}})
   {
      OGRFieldDefn field(name, type);
      require(layer->CreateField(&field) == OGRERR_NONE, "create field");
   }
   for (int i = 0; i < 2; ++i)
   {
      OGRFeature row(layer->GetLayerDefn());
      row.SetFID(41 + i);
      row.SetField(0, i == 0 || mode == "duplicate" ? "001" : mode == "empty" ? " " : "002");
      row.SetField(1, GIntBig(9007199254740993LL + i));
      row.SetField(2, mode == "attribute" ? 2.0 : 1.234567890123 + i);
      if (i == 0)
         row.SetFieldNull(3);
      else
         row.SetField(3, "");
      row.SetField(4, 2020, 2, 29);
      const GByte payload[] = {0, 1, 255};
      row.SetField(5, 3, payload);
      std::string rings = i == 0
                             ? "(0 0,10 0,11 2,9 4,11 6,9 8,10 10,0 10,0 0),(2 2,3 2,3 3,2 3,2 2)"
                             : "(10 0,20 0,20 10,10 10,9 8,11 6,9 4,11 2,10 0)";
      if (i == 1 && mode == "overlap")
         rings = "(6 0,20 0,20 10,6 10,6 0)";
      if (i == 1 && mode == "invalid")
         rings = "(10 0,20 10,20 0,10 10,10 0)";
      if (i == 1 && mode == "gap")
         rings = "(10.1 0,20 0,20 10,10.1 10,9.1 8,11.1 6,9.1 4,11.1 2,10.1 0)";
      if (i == 1 && mode == "node")
         rings = "(10 0,20 0,20 10,10 10,9 8,11 6,9 4,11 2,10.5 1,10 0)";
      std::string wkt = multi ? "MULTIPOLYGON ((" + rings + ")" +
                                   (i == 0 ? ",((30 0,31 0,31 1,30 1,30 0))" : "") + ")"
                              : "POLYGON (" + rings + ")";
      OGRGeometry *geom = nullptr;
      require(OGRGeometryFactory::createFromWkt(wkt.c_str(), nullptr, &geom) == OGRERR_NONE,
              "read WKT");
      row.SetGeometryDirectly(geom);
      require(layer->CreateFeature(&row) == OGRERR_NONE, "create row");
   }
}
void ui(QString path, QString key, QString profile, QString dir)
{
   PublicationDialog dialog;
   auto edit = [&](const char *name, QString text)
   { dialog.findChild<QLineEdit *>(name)->setText(text); };
   edit("input", path);
   edit("key", key);
   edit("layer", "districts");
   edit("profile", profile);
   auto *button = dialog.findChild<QPushButton *>("publish");
   auto wait = [&]
   {
      QElapsedTimer timer;
      timer.start();
      while (!button->isEnabled() && timer.elapsed() < 10000)
      {
         QApplication::processEvents();
         QThread::msleep(1);
      }
      require(button->isEnabled(), "UI worker timeout");
   };
   edit("directory", dir + "-cancel");
   button->click();
   require(!button->isEnabled(), "not asynchronous");
   dialog.reject();
   wait();
   require(!QFile::exists(dir + "-cancel"), "cancel published");
   edit("directory", dir);
   button->click();
   wait();
   require(QFile::exists(dir + "/result.gpkg"), "UI publication");
}
void check(QString program, QString root)
{
   using namespace coverage;
   const Boundary a = {Edge{Point{0, 0}, Point{10, 0}}, Edge{Point{10, 0}, Point{10, 10}},
                       Edge{Point{0, 10}, Point{10, 10}}};
   Boundary b = a;
   b[0] = {Point{0, 0}, Point{0, 10}};
   // У обеих ломаных те же четыре вершины, но разные стороны квадрата.
   require(boundaryUpper(a, b) == 5, "missed maximum between vertices");
   const auto profile = root + "/profile.json";
   const QStringList create = {"--save-profile", profile, "0.9", "2", "4", "4", "0.25"};
   require(QProcess::execute(program, create) == 0, "save profile");
   require(QProcess::execute(program, create) == 4, "overwrote profile");
   const auto path = root + "/original.gpkg";
   fixture(path, "normal");
   const auto original = contents(path);
   auto invoke =
      [&](QString input, QString name, int code, QString key = "code", QStringList options = {})
   {
      const auto dir = root + "/" + name;
      QProcess cmd;
      cmd.start(program, QStringList{input, "districts", key, profile, dir} + options);
      require(cmd.waitForFinished(10000) && cmd.exitStatus() == QProcess::NormalExit, "CLI failed");
      if (cmd.exitCode() != code)
         std::cerr << contents(dir + "/report.json").constData() << name.toStdString() << " "
                   << cmd.readAllStandardError().constData() << "\n";
      require(cmd.exitCode() == code, "wrong status");
      if (code != 4)
         require(QFile::exists(dir + "/result.gpkg") == (code == 0 && options.isEmpty()),
                 "release gate");
      return QJsonDocument::fromJson(contents(dir + "/report.json")).object();
   };
   const auto first = invoke(path, "first", 0);
   require(first["readback_verified"].toBool() && first["runs"].toInt() == 4, "readback or budget");
   const auto again = invoke(path, "again", 0);
   const auto selected = first["selected"].toObject();
   require(selected["tolerance_m"] == again["selected"].toObject()["tolerance_m"] &&
              selected["upper_m"] == again["selected"].toObject()["upper_m"],
           "nondeterministic");
   for (const auto candidate : first["trials"].toArray())
   {
      const auto score = candidate.toObject();
      if (score["accepted"].toBool())
      {
         const auto bound = score["upper_m"].toDouble(), best = selected["upper_m"].toDouble();
         require(bound > best ||
                    (bound == best && score["vertices"].toInt() >= selected["vertices"].toInt()),
                 "wrong winner");
      }
   }
   const auto output = root + "/first/result.gpkg";
   Context ctx;
   auto source = readLayer(ctx.handle, path.toStdString(), "districts", "code", 0);
   auto result = readLayer(ctx.handle, output.toStdString(), "districts", "code", 0);
   require(result.shape.vertices < source.shape.vertices && result.shape.neighbors.size() == 1 &&
              result.shape.exterior == source.shape.exterior,
           "shared boundary not simplified");
   auto &row = *result.rows.at("001");
   require(row.GetFID() == 41 && row.GetFieldDefnRef(1)->GetType() == OFTInteger64 &&
              row.GetFieldAsInteger64(1) == 9007199254740993LL &&
              row.GetFieldDefnRef(2)->GetType() == OFTReal &&
              row.GetFieldAsDouble(2) == 1.234567890123 && row.IsFieldNull(3) &&
              result.rows.at("002")->IsFieldSetAndNotNull(3),
           "field loss");
   invoke(path, "first", 4);
   invoke(path, "verified", 0, "code", {"--check", output, "districts"});
   invoke(path, "by-integer", 0, "population");
   for (QString mode :
        {"overlap", "node", "duplicate", "empty", "degree", "invalid", "gap", "multi"})
   {
      auto file = root + "/" + mode + ".gpkg";
      fixture(file, mode);
      invoke(file, mode, mode == "multi" ? 0 : 2);
   }
   fixture(root + "/changed.gpkg", "attribute");
   auto changed =
      invoke(path, "attr-check", 2, "code", {"--check", root + "/changed.gpkg", "districts"});
   require(changed["message"].toString().contains("index_value"), "missed modified attribute");
   ui(path, "code", profile, root + "/dialog");
   std::stop_source stop;
   const auto cancelled = run({path, "districts", "code", profile, root + "/stopped"},
                              stop.get_token(), [&](int, int) { stop.request_stop(); });
   require(cancelled.status == Status::Cancelled && !QFile::exists(root + "/stopped"),
           "cancelled publication");
   write(profile, R"({"max_ratio":0.1,"max_deviation_m":10,"budget":3})");
   invoke(path, "impossible", 3);
   auto gap = invoke(path, "new-gap", 2, "code", {"--check", root + "/gap.gpkg", "districts"});
   require(gap["message"].toString().contains("Exterior"), "new gap not detected");
   write(profile, R"({"max_ratio":0.9,"max_deviation_m":0.01,"budget":1,"max_tolerance_m":4})");
   auto strict = invoke(path, "unconfirmed", 3);
   const auto rejected = strict["trials"].toArray().first().toObject();
   require(rejected["ratio_ok"].toBool() && !rejected["deviation_confirmed"].toBool(),
           "unexpected rejection reason");
   invoke(path, "check-fail", 3, "code", {"--check", output, "districts"});
   write(profile, R"({"max_ratio":0.9,"max_deviation_m":5,"budget":0})");
   invoke(path, "bad-profile", 2);
   require(original == contents(path), "input modified");
}
} // namespace
int main(int argc, char **argv)
{
   QApplication app(argc, argv);
   GDALAllRegister();
   try
   {
      QTemporaryDir tmp;
      require(tmp.isValid(), "temporary directory");
      check(argv[1], tmp.path());
      if (argc == 4)
         ui(argv[2], "GEO_ID", argv[3], tmp.path() + "/vermont");
   }
   catch (const std::exception &error)
   {
      std::cerr << error.what() << "\n";
      return 1;
   }
   std::cout << "Coverage checks passed\n";
}
