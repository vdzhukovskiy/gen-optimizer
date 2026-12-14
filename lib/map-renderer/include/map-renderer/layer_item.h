#pragma once

#include <QColor>
#include <QGraphicsItem>
#include <QPainterPath>
#include <Qt>
#include <vector>

#include "geometry-importer/feature.h"
#include "map-renderer/map_transform.h"

namespace mr
{

struct LayerStyle
{
   QColor       color      = Qt::black;
   Qt::PenStyle pen_style  = Qt::SolidLine;
   int          z_value    = 0;
};

class LayerItem : public QGraphicsItem
{
public:
   LayerItem(const std::vector<gi::Feature> &features,
             const MapTransform &transform,
             LayerStyle style,
             QGraphicsItem* parent = nullptr);

   QRectF boundingRect() const override;
   void paint(QPainter* p,
              const QStyleOptionGraphicsItem* opt,
              QWidget* widget) override;

private:
   std::vector<QPainterPath> paths_;
   LayerStyle                style_;
   QRectF                    bounds_;
};

} // namespace mr
