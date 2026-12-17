#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

// Geometry-only helper. Each editable segment consists of two quadratics;
// shared endpoints occur once in the input array. Thickness is the third
// coordinate so the same conservative error bound covers pressure.
namespace ControlPointSmooth {
using Point = std::array<double, 3>;

inline Point mix(const Point &a, const Point &b, double t) {
  return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t,
          a[2] + (b[2] - a[2]) * t};
}

inline double distance(const Point &a, const Point &b) {
  return std::hypot(std::hypot(a[0] - b[0], a[1] - b[1]), a[2] - b[2]);
}

inline bool finite(const Point &p) {
  return std::isfinite(p[0]) && std::isfinite(p[1]) &&
         std::isfinite(p[2]);
}

inline bool smoothJoin(const Point &before, const Point &at,
                       const Point &after) {
  const double dx = at[0] - before[0], dy = at[1] - before[1];
  const double ex = after[0] - at[0], ey = after[1] - at[1];
  const double a = std::hypot(dx, dy), b = std::hypot(ex, ey);
  if (a <= 1e-12 || b <= 1e-12) return false;
  // Preserve corners, reversals and degenerate handles.
  return (dx / a) * (ex / b) + (dy / a) * (ey / b) >= 0.996194698;
}

// Fit one quadratic to two consecutive quadratics. Re-split the fitted
// quadratic and compare corresponding Bernstein control points. Their
// maximum deviation bounds the entire curves, not just sampled positions.
inline bool mergePair(const Point *p, Point &control, double &error) {
  if (!smoothJoin(p[1], p[2], p[3])) return false;
  const double left = distance(p[1], p[2]);
  const double right = distance(p[2], p[3]);
  const double t = left / (left + right);
  if (!std::isfinite(t) || t < 1e-6 || t > 1.0 - 1e-6) return false;

  // Solve the two de Casteljau equations for the unknown handle and
  // average the estimates in proportion to their numerical conditioning.
  const Point a = mix(p[0], p[1], 1.0 / t);
  const Point b = mix(p[4], p[3], 1.0 / (1.0 - t));
  control = mix(a, b, 1.0 - t);
  if (!finite(control) || control[2] < 0.0) return false;
  const Point l = mix(p[0], control, t);
  const Point r = mix(control, p[4], t);
  const Point m = mix(l, r, t);
  error = std::max({distance(l, p[1]), distance(m, p[2]),
                    distance(r, p[3])});
  return std::isfinite(error);
}

// A monotone isolated open stroke cannot cross itself. Reserve approximate
// fitting for this case; other drawings require a near-exact fit.
inline bool monotone(const std::vector<Point> &points) {
  if (points.empty()) return false;
  for (int axis = 0; axis < 2; ++axis) {
    if (points.front()[axis] == points.back()[axis]) continue;
    const double sign = points.front()[axis] < points.back()[axis] ? 1 : -1;
    bool ordered = true;
    for (std::size_t i = 1; i < points.size(); ++i)
      if (sign * (points[i][axis] - points[i - 1][axis]) < 0) {
        ordered = false;
        break;
      }
    if (ordered) return true;
  }
  return false;
}

struct Result {
  std::vector<Point> points;
  std::size_t removed = 0;
  double error = 0.0;
};

inline Result simplify(const std::vector<Point> &points, bool closed,
                       double budget) {
  Result result;
  if (points.size() < 5 || (points.size() - 1) % 4 != 0 ||
      !std::isfinite(budget) || budget < 0.0 ||
      !std::all_of(points.begin(), points.end(), finite) ||
      (closed && points.front() != points.back()))
    return result;

  const std::size_t count = (points.size() - 1) / 4 + (closed ? 0 : 1);
  const std::size_t minimum = closed ? 3 : 2;
  if (count <= minimum) return result;

  // Round down to avoid removing more than 30%; permit a single point
  // when the count is small enough that rounding would otherwise stall.
  const std::size_t target =
      std::min(count - minimum, std::max<std::size_t>(1, count * 3 / 10));
  result.points.reserve(points.size());
  result.points.push_back(points.front());
  for (std::size_t i = 0; i + 4 < points.size();) {
    Point a, b;
    double ea = 0.0, eb = 0.0;
    if (result.removed < target && i + 8 < points.size() &&
        smoothJoin(points[i + 3], points[i + 4], points[i + 5]) &&
        mergePair(&points[i], a, ea) && mergePair(&points[i + 4], b, eb)) {
      const double error = std::max(ea, eb);
      if (error <= budget - result.error &&
          smoothJoin(a, points[i + 4], b) &&
          smoothJoin(mix(points[i], points[i + 1], -1.0), points[i], a) &&
          smoothJoin(b, points[i + 8],
                     mix(points[i + 8], points[i + 7], -1.0))) {
        // Outer endpoints remain exact; the original middle anchor becomes
        // the shared point of the two new quadratics.
        result.points.insert(result.points.end(),
                             {a, points[i + 4], b, points[i + 8]});
        result.error += error;
        ++result.removed;
        i += 8;
        continue;
      }
    }
    result.points.insert(result.points.end(), points.begin() + i + 1,
                         points.begin() + i + 5);
    i += 4;
  }
  if (!result.removed) result.points.clear();
  return result;
}
}  // namespace ControlPointSmooth
