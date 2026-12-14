#include "map-renderer/layer_item.h"

#include <QPainter>
#include <type_traits>
#include <utility>

namespace mr
{
namespace
{

void appendPoint(QPainterPath &path, const MapTransform &t, const gi::Point &p)
{
   path.addEllipse(t.toScene(p), 1.5, 1.5);
}

void appendLineString(QPainterPath &path, const MapTransform &t, const gi::LineString &ls)
{
   if (ls.empty())
      return;
   path.moveTo(t.toScene(ls.front()));
   for (std::size_t i = 1; i < ls.size(); ++i)
      path.lineTo(t.toScene(ls[i]));
}

void appendPolygon(QPainterPath &path, const MapTransform &t, const gi::Polygon &poly)
{
   for (const auto &ring : poly)
   {
      if (ring.empty())
         continue;
      appendLineString(path, t, ring);
      path.closeSubpath();
   }
}

QPainterPath buildPath(const gi::Geometry &g, const MapTransform &t)
{
   QPainterPath path;
   std::visit(
      [&](const auto &v)
      {
         using T = std::decay_t<decltype(v)>;
         if constexpr (std::is_same_v<T, gi::Point>)
            appendPoint(path, t, v);
         else if constexpr (std::is_same_v<T, gi::LineString>)
            appendLineString(path, t, v);
         else if constexpr (std::is_same_v<T, gi::Polygon>)
            appendPolygon(path, t, v);
         else if constexpr (std::is_same_v<T, gi::MultiPoint>)
            for (const auto &p : v.points)
               appendPoint(path, t, p);
         else if constexpr (std::is_same_v<T, gi::MultiLine>)
            for (const auto &l : v.lines)
               appendLineString(path, t, l);
         else if constexpr (std::is_same_v<T, gi::MultiPolygon>)
            for (const auto &p : v.polys)
               appendPolygon(path, t, p);
      },
      g);
   return path;
}

} // namespace

LayerItem::LayerItem(const std::vector<gi::Feature> &features, const MapTransform &transform,
                     LayerStyle style, QGraphicsItem *parent)
    : QGraphicsItem(parent), style_(style)
{
   setZValue(style_.z_value);
   paths_.reserve(features.size());
   for (const auto &feature : features)
   {
      auto path = buildPath(feature.geometry, transform);
      if (path.isEmpty())
         continue;
      const auto rect = path.boundingRect();
      bounds_ = paths_.empty() ? rect : bounds_.united(rect);
      paths_.push_back(std::move(path));
   }
   if (!paths_.empty())
      bounds_.adjust(-2, -2, 2, 2);
}

void LayerItem::paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *)
{
   p->setRenderHint(QPainter::Antialiasing, true);
   p->setPen(QPen(style_.color, 0, style_.pen_style));
   p->setBrush(Qt::NoBrush);

   for (const auto &path : paths_)
      p->drawPath(path);
}

QRectF LayerItem::boundingRect() const
{
   return bounds_;
}

} // namespace mr
