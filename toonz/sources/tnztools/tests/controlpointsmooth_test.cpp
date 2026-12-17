// Standalone geometry regressions:
// g++ -std=c++17 -Wall -Wextra -Werror controlpointsmooth_test.cpp -o
// smooth-test
#include "../controlpointsmooth.h"
#include <cassert>
#include <iostream>

using namespace ControlPointSmooth;

std::vector<Point> line(std::size_t count) {
  std::vector<Point> points;
  for (std::size_t i = 0; i < 4 * (count - 1) + 1; ++i)
    points.push_back({static_cast<double>(i), 0.0, 2.0});
  return points;
}

int main() {
  auto p     = line(50);
  auto first = simplify(p, false, 0.1);
  assert(first.removed == 15 && first.points.size() == 137);
  assert(first.points.front() == p.front());
  assert(first.points.back() == p.back());
  double spent = first.error;
  p            = first.points;
  while (p.size() > 5) {
    const auto next = simplify(p, false, 0.1 - spent);
    assert(next.removed > 0);
    assert(next.points.size() + next.removed * 4 == p.size());
    assert(next.points.front() == p.front() && next.points.back() == p.back());
    spent += next.error;
    p = next.points;
  }
  assert(spent <= 0.1 && !simplify(p, false, 0.1).removed);

  // Five editable anchors with sharp corners: no forced reduction.
  p = line(5);
  for (std::size_t i = 0; i < p.size(); ++i)
    p[i][1] = static_cast<double>(i % 8 <= 4 ? i % 8 : 8 - i % 8);
  assert(!simplify(p, false, 0.1).removed);

  // Pressure variations cannot be discarded merely because the line is
  // straight.
  p       = line(3);
  p[2][2] = 20.0;
  assert(!simplify(p, false, 0.1).removed);

  // Closure is exact and the three-point closed minimum is preserved.
  p        = line(4);
  p.back() = p.front();
  assert(!simplify(p, true, 0.1).removed);

  p                = line(3);
  p[2][1]          = 0.02;
  auto approximate = simplify(p, false, 0.1);
  assert(approximate.removed == 1 && approximate.error <= 0.1);
  assert(!simplify(p, false, 0.0).removed);
  assert(monotone(p) && monotone(approximate.points));
  p[3][0] = -1.0;
  assert(!monotone(p));
  p[3][0] = std::nan("");
  assert(!simplify(p, false, 0.1).removed);
  std::cout << "Control point smooth regressions passed\n";
}
