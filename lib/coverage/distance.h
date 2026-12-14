#pragma once
#include "geometry.h"

namespace coverage
{
struct DeviationIssue
{
   std::size_t index;
   double lower, upper;
};
struct Deviation
{
   double upper = 0;
   std::vector<DeviationIssue> issues;
};

void checkTopology(const Shape &original, const Shape &result);
Deviation measureDeviation(const Shape &original, const Shape &result, double limit,
                           std::stop_token stop = {});
} // namespace coverage
