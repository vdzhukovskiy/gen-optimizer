#pragma once
#include "geometry.h"

namespace coverage
{
double boundaryUpper(const Boundary &original, const Boundary &result, std::stop_token stop = {});
double checkShape(const Shape &original, const Shape &result, std::stop_token stop = {});
} // namespace coverage
