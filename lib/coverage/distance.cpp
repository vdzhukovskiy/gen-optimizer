#include "distance.h"

#include <algorithm>
#include <boost/numeric/interval.hpp>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace coverage
{
namespace
{
using Interval = boost::numeric::interval<double>;
template <typename T> T coordinate(const Edge &edge, int axis, T fraction)
{
   return T(edge[0][axis]) + (T(edge[1][axis]) - T(edge[0][axis])) * fraction;
}
Point at(const Edge &edge, double t)
{
   return {coordinate(edge, 0, t), coordinate(edge, 1, t)};
}
double projection(Point p, const Edge &edge)
{
   const double x = edge[1][0] - edge[0][0], y = edge[1][1] - edge[0][1];
   return std::clamp(((p[0] - edge[0][0]) * x + (p[1] - edge[0][1]) * y) / (x * x + y * y), 0., 1.);
}
double squared(Point p, const Edge &edge)
{
   const auto q = at(edge, projection(p, edge));
   const double x = p[0] - q[0], y = p[1] - q[1];
   return x * x + y * y;
}

// Любая пара точек на одном целевом отрезке задаёт допустимое соответствие.
// При линейной интерполяции норма разности не больше максимума на концах.
// Приближённая проекция лишь выбирает точки. Сертификат округляется наружу.
double witness(const Edge &source, double t, const Edge &target)
{
   const double u = projection(at(source, t), target);
   const auto delta = [&](int axis)
   { return coordinate(source, axis, Interval(t)) - coordinate(target, axis, Interval(u)); };
   const auto d = sqrt(square(delta(0)) + square(delta(1))).upper();
   if (!std::isfinite(d))
      throw std::runtime_error("Unconfirmed distance: numeric overflow");
   return d;
}

double bound(const Edge &edge, double lo, double hi, const Boundary &target, int depth,
             int &remaining, std::stop_token stop)
{
   checkStop(stop);
   const auto a = at(edge, lo), b = at(edge, hi);
   double best = std::numeric_limits<double>::infinity(), near_a = best, near_b = best;
   const Edge *chosen = nullptr;
   for (const auto &candidate : target)
   {
      const double da = squared(a, candidate), db = squared(b, candidate);
      near_a = std::min(near_a, da);
      near_b = std::min(near_b, db);
      if (std::max(da, db) < best)
      {
         best = std::max(da, db);
         chosen = &candidate;
      }
   }
   if (!chosen)
      throw std::runtime_error("Unconfirmed distance: no finite witness");
   const double upper = std::max(witness(edge, lo, *chosen), witness(edge, hi, *chosen));
   // Ограничение работы влияет только на плотность оценки. Возвращаем
   // верхнюю границу даже при полном исчерпании бюджета уточнения.
   if (depth >= 20 || remaining == 0 || upper <= std::sqrt(std::max(near_a, near_b)) + 0.001)
      return upper;
   --remaining;
   const double mid = (lo + hi) * 0.5;
   const double left = bound(edge, lo, mid, target, depth + 1, remaining, stop);
   const double right = bound(edge, mid, hi, target, depth + 1, remaining, stop);
   return std::min(upper, std::max(left, right));
}

double directed(const Boundary &source, const Boundary &target, std::stop_token stop)
{
   std::set<Edge> identical(target.begin(), target.end());
   double maximum = 0;
   for (const auto &edge : source)
   {
      checkStop(stop);
      if (identical.contains(edge))
         continue;
      int remaining = 128;
      maximum = std::max(maximum, bound(edge, 0, 1, target, 0, remaining, stop));
   }
   return maximum;
}
} // namespace
double boundaryUpper(const Boundary &original, const Boundary &result, std::stop_token stop)
{
   if (original.empty() || result.empty())
      throw std::runtime_error("Empty boundary");
   return std::max(directed(original, result, stop), directed(result, original, stop));
}
double checkShape(const Shape &original, const Shape &result, std::stop_token stop)
{
   if (original.boundaries.size() != result.boundaries.size())
      throw std::runtime_error("Feature count changed");
   if (original.parts != result.parts)
      throw std::runtime_error("Polygon part count changed");
   if (original.exterior != result.exterior)
      throw std::runtime_error("Exterior or gap changed");
   if (original.neighbors != result.neighbors)
      throw std::runtime_error("Shared-edge neighbors changed");
   double upper = 0;
   for (size_t i = 0; i < original.boundaries.size(); ++i)
      upper = std::max(upper, boundaryUpper(original.boundaries[i], result.boundaries[i], stop));
   return upper;
}
} // namespace coverage
