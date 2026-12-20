#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

namespace afterhours::trend {

struct Point {
  double x = 0;
  double y = 0;
};

struct Trend {
  double per_1k = 0; // median pairwise slope, y units per 1000 x units
  double rising = 0; // fraction of pairs that go up; noise reads about 0.5
  int points = 0;
  long pairs = 0;
  bool degraded = false; // two points is just the two-point delta
  bool valid = false;    // false means unmeasured, which isn't flat
};

inline double median_of(std::vector<double> &values) {
  const std::size_t mid = values.size() / 2;
  std::nth_element(values.begin(),
                   values.begin() + static_cast<std::ptrdiff_t>(mid),
                   values.end());
  const double hi = values[mid];
  if (values.size() % 2 == 1)
    return hi;
  const double lo = *std::max_element(
      values.begin(), values.begin() + static_cast<std::ptrdiff_t>(mid));
  return (lo + hi) / 2;
}

// Theil-Sen, the median of every pairwise slope, because resident size
// arrives in whole pages and one spiked bucket shouldn't move the verdict.
inline Trend theil_sen(const std::vector<Point> &points) {
  Trend result;
  result.points = static_cast<int>(points.size());
  if (points.size() < 2)
    return result;

  std::vector<double> slopes;
  slopes.reserve(points.size() * (points.size() - 1) / 2);
  long up = 0;
  for (std::size_t i = 0; i + 1 < points.size(); ++i) {
    for (std::size_t j = i + 1; j < points.size(); ++j) {
      const double dx = points[j].x - points[i].x;
      if (dx <= 0)
        continue; // a duplicated sample can't be allowed to make an infinity
      const double dy = points[j].y - points[i].y;
      slopes.push_back(dy / dx * 1000);
      if (dy > 0)
        ++up;
    }
  }
  if (slopes.empty())
    return result;

  result.pairs = static_cast<long>(slopes.size());
  result.rising = static_cast<double>(up) / static_cast<double>(result.pairs);
  result.per_1k = median_of(slopes);
  result.degraded = points.size() < 3;
  result.valid = true;
  return result;
}

} // namespace afterhours::trend
