#include "taliasedoutlines.h"

#include "trastercm.h"
#include "tpixelgr.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace {

// Raster coordinates: pixel (x, y) covers the square from node (x, y) to node
// (x + 1, y + 1). Outlines run along the sides of the pixels, from node to
// node.

enum Direction { East, North, West, South };

const int dirX[4] = {1, 0, -1, 0};
const int dirY[4] = {0, 1, 0, -1};

inline int opposite(int dir) { return (dir + 2) & 3; }

const int maxThickness  = 4;        // Thickness is not measured beyond this.
const int thinThickness = 2;        // Up to this thickness, areas are thin.
const int maxEdges      = 1500000;  // More than this isn't flat artwork.

//-----------------------------------------------------------------------------

// Pixels are handled as 32 bit values. Two values belong to the same area when
// their keys are equal.

inline TUINT32 toValue(const TPixel32 &pix) {
  return pix.m == 0 ? 0
                    : (TUINT32)pix.r | (TUINT32)pix.g << 8 |
                          (TUINT32)pix.b << 16 | (TUINT32)pix.m << 24;
}
inline TUINT32 toValue(const TPixelCM32 &pix) { return pix.getValue(); }
inline TUINT32 toValue(const TPixelGR8 &pix) { return pix.value; }

inline void setValue(TPixel32 &pix, TUINT32 v) {
  pix = TPixel32(v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, v >> 24);
}
inline void setValue(TPixelCM32 &pix, TUINT32 v) { pix = TPixelCM32(v); }
inline void setValue(TPixelGR8 &pix, TUINT32 v) { pix = TPixelGR8((int)v); }

// The paint below solid ink, or the ink below solid paint, is not visible.
inline TUINT32 toKey(const TPixelCM32 &, TUINT32 v) {
  TPixelCM32 pix(v);
  if (pix.isPureInk()) return TPixelCM32(pix.getInk(), 0, 0).getValue();
  if (pix.isPurePaint())
    return TPixelCM32(0, pix.getPaint(), TPixelCM32::getMaxTone()).getValue();
  return v;
}
template <class PIXEL>
inline TUINT32 toKey(const PIXEL &, TUINT32 v) {
  return v;
}

inline TUINT32 emptyValue(const TPixel32 &) { return 0; }
inline TUINT32 emptyValue(const TPixelCM32 &) {
  return TPixelCM32(0, 0, TPixelCM32::getMaxTone()).getValue();
}
inline TUINT32 emptyValue(const TPixelGR8 &) { return 255; }

//-----------------------------------------------------------------------------

// Recognizes digital straight segments: the pixel staircases that a straight
// line can produce. Points are nodes one step apart from each other. See
// I. Debled-Rennesson, J.-P. Reveilles, "A linear algorithm for segmentation of
// digital curves", 1995.
//
// All points satisfy m_mu <= m_a * x - m_b * y < m_mu + m_a + m_b, with x and y
// relative to the first point and mirrored to the first quadrant.
class StraightSegment {
  TPoint m_origin, m_last;
  int m_signX, m_signY;
  int m_a, m_b, m_mu;
  TPoint m_firstUpper, m_lastUpper, m_firstLower, m_lastLower;

public:
  explicit StraightSegment(const TPoint &p)
      : m_origin(p)
      , m_last(p)
      , m_signX(0)
      , m_signY(0)
      , m_a(0)
      , m_b(0)
      , m_mu(0) {}

  //! Returns false, without adding the point, if the result isn't straight.
  bool add(const TPoint &p) {
    TPoint step = p - m_last;
    int signX = m_signX, signY = m_signY;
    if (step.x) {
      if (signX == -step.x) return false;
      signX = step.x;
    } else {
      if (signY == -step.y) return false;
      signY = step.y;
    }
    TPoint q((p.x - m_origin.x) * signX, (p.y - m_origin.y) * signY);

    if (m_a == 0 && m_b == 0) {
      m_a         = step.x ? 0 : 1;
      m_b         = step.x ? 1 : 0;
      m_lastUpper = m_lastLower = q;
    } else {
      int r = m_a * q.x - m_b * q.y, width = m_a + m_b;
      if (r < m_mu - 1 || r > m_mu + width) return false;
      if (r == m_mu - 1) {
        m_firstLower = m_lastLower;
        m_lastUpper  = q;
        m_a          = q.y - m_firstUpper.y;
        m_b          = q.x - m_firstUpper.x;
        m_mu         = m_a * q.x - m_b * q.y;
      } else if (r == m_mu + width) {
        m_firstUpper = m_lastUpper;
        m_lastLower  = q;
        m_a          = q.y - m_firstLower.y;
        m_b          = q.x - m_firstLower.x;
        m_mu         = m_a * q.x - m_b * q.y - m_a - m_b + 1;
      } else {
        if (r == m_mu) m_lastUpper = q;
        if (r == m_mu + width - 1) m_lastLower = q;
      }
    }
    m_signX = signX;
    m_signY = signY;
    m_last  = p;
    return true;
  }
};

//-----------------------------------------------------------------------------

struct Line {
  TPointD m_point, m_dir;

  TPointD project(const TPointD &p) const {
    return m_point + ((p - m_point) * m_dir) * m_dir;
  }
};

inline TPointD clampAround(const TPointD &p, const TPoint &node) {
  // An outline that stays closer than half a pixel to the sides of the pixels
  // never crosses the center of a pixel.
  const double limit = 0.49;
  return TPointD(tcrop(p.x, node.x - limit, node.x + limit),
                 tcrop(p.y, node.y - limit, node.y + limit));
}

inline double dominant(const TPointD &p) {
  return std::max(std::abs(p.x), std::abs(p.y));
}

}  // namespace

//=============================================================================
// TAliasedOutlines::Builder
//-----------------------------------------------------------------------------

class TAliasedOutlines::Builder {
  TAliasedOutlines &m_out;

  int m_lx, m_ly;  // Size, with a border of one empty pixel on each side
  std::vector<TUINT32> m_values, m_keys;
  std::vector<UCHAR> m_thickness;
  std::vector<UCHAR> m_visited;

  // Nodes where more than two pixel sides meet.
  struct Junction {
    int m_partner[4];            // Direction where the outline goes on, or -1
    std::vector<int> m_through;  // Vertices of the outlines that go through
    std::vector<int> m_ends;     // Vertices of the outlines that end here
    bool m_joined;               // The outlines touch each other
  };
  std::unordered_map<int, Junction> m_junctions;

  struct Chain {
    std::vector<TPoint> m_nodes;
    std::vector<int> m_dirs;
    bool m_closed;
  };

public:
  Builder(TAliasedOutlines &out) : m_out(out) {}

  template <class PIXEL>
  bool build(const TRasterPT<PIXEL> &ras) {
    readPixels<PIXEL>(ras);
    return trace();
  }

private:
  int pixelIndex(int x, int y) const { return y * m_lx + x; }
  TUINT32 key(int x, int y) const { return m_keys[pixelIndex(x, y)]; }

  template <class PIXEL>
  void readPixels(const TRasterPT<PIXEL> &ras) {
    m_lx           = ras->getLx() + 2;
    m_ly           = ras->getLy() + 2;
    const PIXEL px = PIXEL();
    m_values.assign((size_t)m_lx * m_ly, emptyValue(px));
    m_keys.assign((size_t)m_lx * m_ly, toKey(px, emptyValue(px)));

    ras->lock();
    for (int y = 0; y < ras->getLy(); ++y) {
      const PIXEL *pix = ras->pixels(y), *end = pix + ras->getLx();
      int i = pixelIndex(1, y + 1);
      for (; pix != end; ++pix, ++i) {
        m_values[i] = toValue(*pix);
        m_keys[i]   = toKey(px, m_values[i]);
      }
    }
    ras->unlock();

    // Smallest of the lengths of the row and column pieces around each pixel
    m_thickness.assign(m_keys.size(), maxThickness);
    for (int y = 0; y < m_ly; ++y) measure(pixelIndex(0, y), 1, m_lx);
    for (int x = 0; x < m_lx; ++x) measure(x, m_lx, m_ly);
  }

  void measure(int start, int step, int count) {
    for (int i = 0; i < count;) {
      TUINT32 k = m_keys[start + i * step];
      int j     = i + 1;
      while (j < count && m_keys[start + j * step] == k) ++j;
      // The empty area goes on outside of the raster
      if (j - i < maxThickness && i > 0 && j < count)
        for (int l = i; l < j; ++l) {
          UCHAR &t = m_thickness[start + l * step];
          t        = std::min(t, (UCHAR)(j - i));
        }
      i = j;
    }
  }

  // Pixels at the sides of the step from a node in the given direction.
  int leftPixel(const TPoint &n, int dir) const {
    return pixelIndex(n.x - (dir == North || dir == West),
                      n.y - (dir == West || dir == South));
  }
  int rightPixel(const TPoint &n, int dir) const {
    return pixelIndex(n.x - (dir == West || dir == South),
                      n.y - (dir == East || dir == South));
  }

  bool isOutline(const TPoint &n, int dir) const {
    // Only the empty border is outside of these nodes
    TPoint m(n.x + dirX[dir], n.y + dirY[dir]);
    if (m.x < 1 || m.y < 1 || m.x >= m_lx || m.y >= m_ly) return false;
    return m_keys[leftPixel(n, dir)] != m_keys[rightPixel(n, dir)];
  }

  static TPoint next(const TPoint &n, int dir) {
    return TPoint(n.x + dirX[dir], n.y + dirY[dir]);
  }

  bool visit(const TPoint &n, int dir) {
    const TPoint m = dir == East || dir == North ? n : next(n, dir);
    UCHAR &v       = m_visited[pixelIndex(m.x, m.y)];
    UCHAR bit      = dir == East || dir == West ? 1 : 2;
    if (v & bit) return false;
    v |= bit;
    return true;
  }

  int outlineDirs(const TPoint &n, int dirs[4]) const {
    int count = 0;
    for (int d = 0; d < 4; ++d)
      if (isOutline(n, d)) dirs[count++] = d;
    return count;
  }

  // Average direction of the outline that leaves the node.
  TPointD heading(const TPoint &n, int dir) const {
    TPointD sum;
    TPoint p = n;
    for (int i = 0; i < 10; ++i) {
      p = next(p, dir);
      sum += convert(p - n);
      int dirs[4];
      if (outlineDirs(p, dirs) != 2) break;
      dir = dirs[0] == opposite(dir) ? dirs[1] : dirs[0];
    }
    return normalize(sum);
  }

  void addJunction(const TPoint &n, const int dirs[4], int count) {
    Junction &j = m_junctions[pixelIndex(n.x, n.y)];
    std::fill(j.m_partner, j.m_partner + 4, -1);
    j.m_joined = true;

    TPointD h[4];
    for (int i = 0; i < count; ++i) h[dirs[i]] = heading(n, dirs[i]);
    auto pair = [&](int a, int b) {
      j.m_partner[a] = b;
      j.m_partner[b] = a;
    };

    if (count == 3) {
      // The two sides that make the straightest outline go through
      int best[2] = {0, 0};
      double min  = 2;
      for (int a = 0; a < 3; ++a)
        for (int b = a + 1; b < 3; ++b) {
          double d = h[dirs[a]] * h[dirs[b]];
          if (dirs[b] == opposite(dirs[a])) d -= 0.05;
          if (d < min) min = d, best[0] = dirs[a], best[1] = dirs[b];
        }
      pair(best[0], best[1]);
      return;
    }

    bool crossing = true;
    for (int d = 0; d < 4; ++d) crossing = crossing && isOutline(next(n, d), d);
    if (crossing) {
      pair(East, West);
      pair(North, South);
      return;
    }

    // One of the diagonals is connected through the node: the one that makes
    // the straightest outlines or, when similar, the thinnest area.
    int sw = pixelIndex(n.x - 1, n.y - 1), se = pixelIndex(n.x, n.y - 1);
    int nw = pixelIndex(n.x - 1, n.y), ne = pixelIndex(n.x, n.y);
    double rising    = h[North] * h[West] + h[South] * h[East];
    double falling   = h[North] * h[East] + h[South] * h[West];
    bool sameRising  = m_keys[sw] == m_keys[ne],
         sameFalling = m_keys[nw] == m_keys[se];
    if (sameRising != sameFalling)
      (sameRising ? rising : falling) -= 1;
    else
      rising += 0.1 * (std::min(m_thickness[sw], m_thickness[ne]) -
                       std::min(m_thickness[nw], m_thickness[se]));
    if (rising <= falling) {
      pair(North, West);
      pair(South, East);
      j.m_joined = !sameRising;
    } else {
      pair(North, East);
      pair(South, West);
      j.m_joined = !sameFalling;
    }
  }

  //---------------------------------------------------------------------------

  bool trace() {
    int edgeCount = 0;
    for (size_t i = m_lx; i < m_keys.size(); ++i)
      edgeCount +=
          (m_keys[i] != m_keys[i - 1]) + (m_keys[i] != m_keys[i - m_lx]);
    if (edgeCount > maxEdges) return false;
    m_out.m_edges.reserve(edgeCount);
    m_out.m_vertices.reserve(edgeCount + edgeCount / 8);

    m_visited.assign(m_keys.size(), 0);

    std::vector<TPoint> starts;
    for (int y = 1; y < m_ly; ++y)
      for (int x = 1; x < m_lx; ++x) {
        TUINT32 ne = key(x, y), nw = key(x - 1, y), se = key(x, y - 1),
                sw = key(x - 1, y - 1);
        if (ne == nw && ne == se && ne == sw) continue;
        TPoint n(x, y);
        starts.push_back(n);
        int dirs[4], count = outlineDirs(n, dirs);
        if (count > 2) addJunction(n, dirs, count);
      }

    // Outlines that end at a junction, then the closed ones
    for (const TPoint &n : starts) {
      auto it = m_junctions.find(pixelIndex(n.x, n.y));
      if (it == m_junctions.end()) continue;
      for (int d = 0; d < 4; ++d)
        if (isOutline(n, d) && it->second.m_partner[d] < 0) addChain(n, d);
    }
    for (const TPoint &n : starts)
      for (int d = 0; d < 2; ++d)
        if (isOutline(n, d)) addChain(n, d);

    for (auto &it : m_junctions) {
      Junction &j = it.second;
      if (!j.m_joined) continue;
      TPointD pos;
      for (int v : j.m_through) pos += m_out.m_vertices[v].m_pos;
      Vertex joined = m_out.m_vertices[j.m_through[0]];
      joined.m_pos  = pos * (1.0 / j.m_through.size());
      for (int v : j.m_through) m_out.m_vertices[v] = joined;
      for (int v : j.m_ends) m_out.m_vertices[v] = joined;
    }
    return true;
  }

  void addChain(const TPoint &start, int startDir) {
    if (!visit(start, startDir)) return;

    Chain c;
    c.m_closed = false;
    TPoint n   = start;
    int dir    = startDir;
    for (;;) {
      c.m_nodes.push_back(n);
      c.m_dirs.push_back(dir);
      n       = next(n, dir);
      auto it = m_junctions.find(pixelIndex(n.x, n.y));
      if (it != m_junctions.end()) {
        dir = it->second.m_partner[opposite(dir)];
        if (dir < 0) break;
      } else {
        int dirs[4];
        outlineDirs(n, dirs);
        dir = dirs[0] == opposite(dir) ? dirs[1] : dirs[0];
      }
      if (!visit(n, dir)) {
        c.m_closed = true;
        break;
      }
    }
    if (!c.m_closed) c.m_nodes.push_back(n);

    straighten(c);
  }

  //---------------------------------------------------------------------------

  // Finds the turns that aren't steps of a staircase. A step is one pixel long
  // and has opposite turns at its ends.
  static std::vector<int> findCorners(const Chain &c) {
    const int n = (int)c.m_dirs.size();
    std::vector<int> turns, corners;  // Indices of nodes
    for (int i = c.m_closed ? 0 : 1; i < n; ++i)
      if (c.m_dirs[i] != c.m_dirs[(i + n - 1) % n]) turns.push_back(i);

    const int count = (int)turns.size();
    auto side       = [&](int t) {
      int i = turns[t];
      return (c.m_dirs[i] - c.m_dirs[(i + n - 1) % n]) & 3;
    };
    auto isStep = [&](int t0, int t1) {
      if (c.m_closed) {
        t0 = (t0 + count) % count;
        t1 = t1 % count;
      } else {
        // The outline may go on beyond its ends
        if (t0 < 0) return turns[t1] == 1;
        if (t1 >= count) return turns[t0] == n - 1;
      }
      return (turns[t1] - turns[t0] + n) % n == 1 && side(t0) != side(t1);
    };
    for (int t = 0; t < count; ++t)
      if (!isStep(t - 1, t) && !isStep(t, t + 1)) corners.push_back(turns[t]);
    return corners;
  }

  void straighten(Chain &c) {
    std::vector<int> corners = findCorners(c);
    const int edgeCount      = (int)c.m_dirs.size();

    if (c.m_closed && !corners.empty()) {
      // Start from a corner
      std::rotate(c.m_nodes.begin(), c.m_nodes.begin() + corners[0],
                  c.m_nodes.end());
      std::rotate(c.m_dirs.begin(), c.m_dirs.begin() + corners[0],
                  c.m_dirs.end());
      for (int i = (int)corners.size() - 1; i >= 0; --i)
        corners[i] -= corners[0];
      c.m_nodes.push_back(c.m_nodes[0]);
      corners.push_back(edgeCount);
    } else if (!c.m_closed) {
      corners.insert(corners.begin(), 0);
      corners.push_back(edgeCount);
    }

    std::vector<TPointD> pos(c.m_nodes.size());
    if (corners.empty())
      fitClosed(c.m_nodes, pos);
    else {
      const int pieces = (int)corners.size() - 1;
      std::vector<std::array<Line, 2>> ends(pieces);
      for (int i = 0; i < pieces; ++i)
        ends[i] = fitOpen(c.m_nodes, corners[i], corners[i + 1], pos);
      for (int i = c.m_closed ? 0 : 1; i < pieces; ++i) {
        const Line &l0 = ends[(i + pieces - 1) % pieces][1], &l1 = ends[i][0];
        const TPoint &node = c.m_nodes[corners[i]];
        double cr          = cross(l0.m_dir, l1.m_dir);
        TPointD p =
            std::abs(cr) > 0.4
                ? l0.m_point +
                      (cross(l1.m_point - l0.m_point, l1.m_dir) / cr) * l0.m_dir
                : 0.5 * (l0.project(convert(node)) + l1.project(convert(node)));
        pos[corners[i]] = clampAround(p, node);
      }
      if (c.m_closed) {
        pos.pop_back();
        c.m_nodes.pop_back();
      }
    }

    smooth(c, corners, pos);
    addToOutput(c, pos);
  }

  //! Evens out the small kinks between straight segments.
  static void smooth(const Chain &c, const std::vector<int> &corners,
                     std::vector<TPointD> &pos) {
    const int n = (int)pos.size();
    std::vector<bool> fixed(n, false);
    for (int i : corners) fixed[i % n] = true;
    std::vector<TPointD> old;
    for (int pass = 0; pass < 3; ++pass) {
      old = pos;
      for (int i = 0; i < n; ++i)
        if (!fixed[i])
          pos[i] = clampAround(
              0.25 * (old[(i + n - 1) % n] + old[(i + 1) % n]) + 0.5 * old[i],
              c.m_nodes[i]);
    }
  }

  // Collects the straight segments that can't be extended at either end. Each
  // node takes the average of its projections on the lines of the segments that
  // contain it. Nodes near the middle of a segment follow it the most.
  class Fitter {
    const std::vector<TPoint> &m_nodes;
    int m_first, m_size;  // Nodes repeat after m_size when closed
    bool m_closed;
    std::vector<double> m_x, m_y, m_xx, m_xy, m_yy;  // Partial sums
    std::vector<TPointD> m_sum;
    std::vector<double> m_weight;

  public:
    Line m_firstLine, m_lastLine;

    Fitter(const std::vector<TPoint> &nodes, int first, int size, bool closed)
        : m_nodes(nodes)
        , m_first(first)
        , m_size(size)
        , m_closed(closed)
        , m_sum(size)
        , m_weight(size, 0.0) {
      const int n = closed ? 3 * size : size;
      m_x.resize(n + 1), m_y.resize(n + 1);
      m_xx.resize(n + 1), m_xy.resize(n + 1), m_yy.resize(n + 1);
      for (int i = 0; i < n; ++i) {
        TPointD p   = relative(i);
        m_x[i + 1]  = m_x[i] + p.x;
        m_y[i + 1]  = m_y[i] + p.y;
        m_xx[i + 1] = m_xx[i] + p.x * p.x;
        m_xy[i + 1] = m_xy[i] + p.x * p.y;
        m_yy[i + 1] = m_yy[i] + p.y * p.y;
      }
    }

    const TPoint &node(int i) const { return m_nodes[m_first + i % m_size]; }
    TPointD relative(int i) const { return convert(node(i) - node(0)); }

    // Last node of the longest segment from the given node
    int extend(int from, int step, int limit) const {
      StraightSegment segment(node(from));
      int i = from;
      while (i != limit && segment.add(node(i + step))) i += step;
      return i;
    }

    void addSegment(int b, int e) {
      const double n = e - b + 1;
      TPointD c((m_x[e + 1] - m_x[b]) / n, (m_y[e + 1] - m_y[b]) / n);
      double xx = (m_xx[e + 1] - m_xx[b]) / n - c.x * c.x;
      double xy = (m_xy[e + 1] - m_xy[b]) / n - c.x * c.y;
      double yy = (m_yy[e + 1] - m_yy[b]) / n - c.y * c.y;

      Line line;
      double angle = 0.5 * std::atan2(2 * xy, xx - yy);
      line.m_dir   = TPointD(std::cos(angle), std::sin(angle));
      line.m_point = c + convert(node(0));
      if (m_weight[0] == 0.0 && b == 0) m_firstLine = line;
      m_lastLine = line;

      for (int i = b; i <= e; ++i) {
        double w = std::min(i - b, e - i) / n + 0.01;
        m_sum[i % m_size] += w * line.project(convert(node(i)));
        m_weight[i % m_size] += w;
      }
    }

    void run() {
      const int last = m_closed ? 3 * m_size - 1 : m_size - 1;
      int b = 0, e = extend(0, 1, last), end = last;
      if (m_closed) {
        // The first segment may be extensible backwards
        b   = extend(e + 1, -1, 0);
        e   = extend(b, 1, last);
        end = b + m_size;
      }
      for (;;) {
        addSegment(b, e);
        if (e >= last) break;
        b = extend(e + 1, -1, 0);
        if (m_closed && b >= end) break;
        e = extend(b, 1, last);
      }
    }

    TPointD result(int i) const {
      return clampAround(m_sum[i] * (1.0 / m_weight[i]), node(i));
    }
  };

  static void fitClosed(const std::vector<TPoint> &nodes,
                        std::vector<TPointD> &pos) {
    Fitter fitter(nodes, 0, (int)nodes.size(), true);
    fitter.run();
    for (int i = 0; i < (int)nodes.size(); ++i) pos[i] = fitter.result(i);
  }

  static std::array<Line, 2> fitOpen(const std::vector<TPoint> &nodes,
                                     int first, int last,
                                     std::vector<TPointD> &pos) {
    Fitter fitter(nodes, first, last - first + 1, false);
    fitter.run();
    for (int i = first; i <= last; ++i) pos[i] = fitter.result(i - first);
    return {fitter.m_firstLine, fitter.m_lastLine};
  }

  //---------------------------------------------------------------------------

  //! Tells if there is another thin area next to the one of the given pixel.
  bool isThinBeyond(int pixel, int step) const {
    // Thin areas end before the borders of the raster
    const TUINT32 k = m_keys[pixel];
    for (int i = 0; i <= maxThickness; ++i, pixel += step) {
      if (pixel < 0 || pixel >= (int)m_keys.size()) return false;
      if (m_keys[pixel] != k) return m_thickness[pixel] <= thinThickness;
    }
    return false;
  }

  void addToOutput(const Chain &c, const std::vector<TPointD> &pos) {
    const int edges = (int)c.m_dirs.size(), count = (int)pos.size();
    const int base = (int)m_out.m_vertices.size();
    auto index     = [&](int i, int n) {
      return c.m_closed ? ((i % n) + n) % n : tcrop(i, 0, n - 1);
    };

    for (int i = 0; i < count; ++i) {
      Vertex v;
      // Remove the empty border
      v.m_pos = pos[i] - TPointD(1, 1);

      TPointD d = pos[index(i + 2, count)] - pos[index(i - 2, count)];
      if (norm2(d) < 1e-6) d = pos[index(i + 1, count)] - pos[i];
      v.m_normal = norm2(d) < 1e-6 ? TPointD() : normalize(TPointD(d.y, -d.x));

      int side = 0;
      std::fill(v.m_thickness, v.m_thickness + 2, (UCHAR)maxThickness);
      std::fill(v.m_inner, v.m_inner + 2, false);
      for (int k = i - 2; k < i + 2; ++k) {
        int e = index(k, edges), dir = c.m_dirs[e];
        int l = leftPixel(c.m_nodes[e], dir), r = rightPixel(c.m_nodes[e], dir);
        UCHAR tl = m_thickness[l], tr = m_thickness[r];
        side += tl < tr ? 1 : tl > tr ? -1 : 0;
        v.m_thickness[0] = std::min(v.m_thickness[0], tl);
        v.m_thickness[1] = std::min(v.m_thickness[1], tr);
        if (tl <= thinThickness && tr <= thinThickness) {
          v.m_inner[0] = v.m_inner[0] || isThinBeyond(l, l - r);
          v.m_inner[1] = v.m_inner[1] || isThinBeyond(r, r - l);
        }
      }
      v.m_thinSide = side / 4.0f;
      m_out.m_vertices.push_back(v);

      auto it = m_junctions.find(pixelIndex(c.m_nodes[i].x, c.m_nodes[i].y));
      if (it != m_junctions.end()) {
        bool end = !c.m_closed && (i == 0 || i == count - 1);
        (end ? it->second.m_ends : it->second.m_through).push_back(base + i);
      }
    }

    if (c.m_closed && edges == 4) {
      const bool leftInside = c.m_dirs[1] == ((c.m_dirs[0] + 1) & 3);
      const int inside      = leftInside ? leftPixel(c.m_nodes[0], c.m_dirs[0])
                                         : rightPixel(c.m_nodes[0], c.m_dirs[0]);
      m_out.m_dots.push_back({(int)m_out.m_edges.size(), m_values[inside]});
    }

    for (int i = 0; i < edges; ++i) {
      Edge e;
      e.m_v0    = base + i;
      e.m_v1    = base + (i + 1) % count;
      e.m_left  = m_values[leftPixel(c.m_nodes[i], c.m_dirs[i])];
      e.m_right = m_values[rightPixel(c.m_nodes[i], c.m_dirs[i])];
      m_out.m_edges.push_back(e);
    }
  }
};

//=============================================================================
// TAliasedOutlines
//-----------------------------------------------------------------------------

TAliasedOutlines::TAliasedOutlines(const TRasterP &ras)
    : m_ras(ras), m_valid(false) {
  if (!ras || ras->isEmpty()) return;
  Builder builder(*this);
  if (TRaster32P ras32 = ras)
    m_valid = builder.build<TPixel32>(ras32);
  else if (TRasterCM32P rasCM = ras)
    m_valid = builder.build<TPixelCM32>(rasCM);
  else if (TRasterGR8P rasGR = ras)
    m_valid = builder.build<TPixelGR8>(rasGR);
}

//-----------------------------------------------------------------------------

namespace {

struct Crossing {
  float m_x;
  TUINT32 m_left, m_right;
  bool operator<(const Crossing &c) const { return m_x < c.m_x; }
};

template <class PIXEL>
void fillRows(const TRasterPT<PIXEL> &out, std::vector<Crossing> &crossings,
              const std::vector<int> &rows) {
  const PIXEL px    = PIXEL();
  const int lx      = out->getLx();
  const TUINT32 bg  = emptyValue(px);
  const TUINT32 bgk = toKey(px, bg);

  // Areas at the current position. An area is entered and left once, unless
  // outlines overlap.
  struct Area {
    TUINT32 m_key, m_value;
    int m_count;
  };
  std::vector<Area> areas;
  auto count = [&](TUINT32 value, int delta) {
    TUINT32 k = toKey(px, value);
    for (size_t i = 0; i < areas.size(); ++i)
      if (areas[i].m_key == k) {
        if (delta > 0) areas[i].m_value = value;
        if (!(areas[i].m_count += delta)) areas.erase(areas.begin() + i);
        return;
      }
    areas.push_back({k, value, delta});
  };

  out->lock();
  for (int y = 0; y < out->getLy(); ++y) {
    PIXEL *pix = out->pixels(y);
    auto begin = crossings.begin() + rows[y],
         end   = crossings.begin() + rows[y + 1];
    std::sort(begin, end);

    areas.assign(1, {bgk, bg, 1});
    int x = 0;
    for (auto c = begin;; ++c) {
      int x1 = c == end ? lx : tcrop((int)std::ceil(c->m_x - 0.5f), x, lx);
      if (x1 > x) {
        TUINT32 value = bg;
        for (const Area &a : areas)
          if (a.m_count > 0) value = a.m_value;
        PIXEL p;
        setValue(p, value);
        std::fill(pix + x, pix + x1, p);
        x = x1;
      }
      if (c == end) break;
      count(c->m_right, 1);
      count(c->m_left, -1);
    }
  }
  out->unlock();
}

// Piece of the center of a line one pixel thick, or a dot of the same thickness
struct ThinSegment {
  TPointD m_p0, m_p1;
  TUINT32 m_value;
  bool m_steep;
};

//! Fills the pixels missing from thin lines, where the outlines at the two
//! sides of a line are slightly closer than one pixel. The first segments have
//! precedence. The others move aside.
template <class PIXEL>
void connectThinLines(const TRasterPT<PIXEL> &out,
                      const std::vector<ThinSegment> &segments) {
  if (segments.empty()) return;
  const PIXEL px = PIXEL();
  std::vector<bool> taken((size_t)out->getLx() * out->getLy(), false);
  out->lock();
  for (const ThinSegment &s : segments) {
    // u is the axis followed by the line, v the axis crossed by it
    double u0 = s.m_steep ? s.m_p0.y : s.m_p0.x;
    double v0 = s.m_steep ? s.m_p0.x : s.m_p0.y;
    double u1 = s.m_steep ? s.m_p1.y : s.m_p1.x;
    double v1 = s.m_steep ? s.m_p1.x : s.m_p1.y;
    if (u0 > u1) std::swap(u0, u1), std::swap(v0, v1);
    if (u0 == u1) {
      u0 = std::floor(u0);
      u1 = u0 + 1;
    }
    const int lu    = s.m_steep ? out->getLy() : out->getLx();
    const int lv    = s.m_steep ? out->getLx() : out->getLy();
    const int begin = (int)std::ceil(tcrop(u0 - 0.5, 0.0, (double)lu));
    const int end   = (int)std::ceil(tcrop(u1 - 0.5, 0.0, (double)lu));
    const TUINT32 k = toKey(px, s.m_value);
    for (int u = begin; u < end; ++u) {
      double v   = v0 + (u + 0.5 - u0) / (u1 - u0) * (v1 - v0);
      auto pixel = [&](int v) {
        return s.m_steep ? out->pixels(u) + v : out->pixels(v) + u;
      };
      auto index = [&](int v) {
        return s.m_steep ? (size_t)u * lv + v : (size_t)v * lu + u;
      };
      const int center = tfloor(v);
      if (center < 0 || center >= lv) continue;
      // The closest pixel, and the second closest one
      const int nearby[2] = {center,
                             v - center < 0.5 ? center - 1 : center + 1};
      int found           = -1;
      for (int p : nearby)
        if (found < 0 && p >= 0 && p < lv && toKey(px, toValue(*pixel(p))) == k)
          found = p;
      for (int p : nearby)
        if (found < 0 && p >= 0 && p < lv && !taken[index(p)]) {
          found = p;
          setValue(*pixel(p), s.m_value);
        }
      if (found >= 0) taken[index(found)] = true;
    }
  }
  out->unlock();
}

}  // namespace

//-----------------------------------------------------------------------------

TRasterP TAliasedOutlines::fill(const TPointD &p00, const TPointD &p10,
                                const TPointD &p01, const TPointD &p11,
                                const TRect &rect) const {
  if (!m_valid || rect.isEmpty()) return TRasterP();

  const double corners[4] = {
      cross(p10 - p00, p01 - p00), cross(p10 - p00, p11 - p10),
      cross(p11 - p01, p01 - p00), cross(p11 - p01, p11 - p10)};
  const bool mirrored = corners[0] < 0;
  for (double c : corners)
    if (std::abs(c) < 1e-6 || (c < 0) != mirrored) return TRasterP();

  const double lx = m_ras->getLx(), ly = m_ras->getLy();
  TPointD origin   = p00 - convert(rect.getP00());
  const TPointD du = (p10 - p00) * (1 / lx), dv = (p01 - p00) * (1 / ly);
  const TPointD duv = (p11 - p10 - p01 + p00) * (1 / (lx * ly));

  // Quarter turns and mirroring keep the pixels as they are.
  auto isUnit = [](const TPointD &d) {
    return areAlmostEqual(std::abs(d.x) + std::abs(d.y), 1.0) &&
           areAlmostEqual(dominant(d), 1.0);
  };
  const bool samePixels =
      isUnit(du) && isUnit(dv) && areAlmostEqual(norm2(duv), 0.0);
  if (samePixels) origin = TPointD(tround(origin.x), tround(origin.y));

  std::vector<TPointD> points(m_vertices.size());
  // From the outline to the center of the lines one pixel thick at its left and
  // right sides, null elsewhere
  std::vector<std::array<TPointD, 2>> centers(m_vertices.size());
  for (size_t i = 0; i < points.size(); ++i) {
    const Vertex &v = m_vertices[i];
    TPointD p = origin + v.m_pos.x * du + v.m_pos.y * (dv + v.m_pos.x * duv);

    const int thickness = std::min(v.m_thickness[0], v.m_thickness[1]);
    if (!samePixels && thickness < maxThickness) {
      // A line made of pixels looks even, without gaps, when it covers a whole
      // number of pixels along the axis it crosses. Set that thickness.
      TPointD jx = du + v.m_pos.y * duv, jy = dv + v.m_pos.x * duv;
      double det = cross(jx, jy);
      TPointD n((jy.y * v.m_normal.x - jx.y * v.m_normal.y) / det,
                (jx.x * v.m_normal.y - jy.x * v.m_normal.x) / det);
      double length = norm(n);
      if (length > 1e-6) {
        double stretch = 1 / length;
        n              = n * stretch;
        auto toPixels  = [&](int t) {
          return std::max(1.0, std::floor(t * stretch + 0.5));
        };
        const double pixels = toPixels(thickness);
        if (thickness <= thinThickness || pixels == 1) {
          double wanted  = pixels * dominant(n);
          double current = thickness * dominant(v.m_normal) * stretch;
          p += (0.5 * v.m_thinSide * (wanted - current)) * n;
        }
        for (int side = 0; side < 2; ++side)
          if (v.m_thickness[side] < maxThickness &&
              toPixels(v.m_thickness[side]) == 1)
            centers[i][side] = ((side == 0 ? -0.5 : 0.5) * dominant(n)) * n;
      }
    }
    points[i] = p;
  }

  // Cross the outlines with the centers of the pixel rows
  const int outLy = rect.getLy();
  auto rowRange   = [&](const Edge &e, int &y0, int &y1) {
    double a = points[e.m_v0].y, b = points[e.m_v1].y;
    if (a > b) std::swap(a, b);
    y0 = (int)std::ceil(tcrop(a - 0.5, 0.0, (double)outLy));
    y1 = (int)std::ceil(tcrop(b - 0.5, 0.0, (double)outLy));
  };
  std::vector<int> rows(outLy + 1, 0);
  for (const Edge &e : m_edges) {
    int y0, y1;
    rowRange(e, y0, y1);
    for (int y = y0; y < y1; ++y) ++rows[y];
  }
  int total = 0;
  for (int &r : rows) {
    int count = r;
    r         = total;
    total += count;
  }
  std::vector<Crossing> crossings(total);
  std::vector<int> position(rows.begin(), rows.end() - 1);
  for (const Edge &e : m_edges) {
    int y0, y1;
    rowRange(e, y0, y1);
    if (y0 >= y1) continue;
    const TPointD &a = points[e.m_v0], &b = points[e.m_v1];
    const bool swapSides = (b.y < a.y) != mirrored;
    const double slope   = (b.x - a.x) / (b.y - a.y);
    for (int y = y0; y < y1; ++y) {
      Crossing &c = crossings[position[y]++];
      c.m_x       = (float)(a.x + (y + 0.5 - a.y) * slope);
      c.m_left    = swapSides ? e.m_right : e.m_left;
      c.m_right   = swapSides ? e.m_left : e.m_right;
    }
  }

  std::vector<ThinSegment> thinSegments, outerSegments;
  for (const Dot &d : m_dots) {
    TPointD center;
    for (int i = 0; i < 4; ++i)
      center += 0.25 * points[m_edges[d.m_edge + i].m_v0];
    thinSegments.push_back({center, center, d.m_value, false});
  }
  for (const Edge &e : m_edges)
    for (int side = 0; side < 2; ++side) {
      const TPointD &c0 = centers[e.m_v0][side], &c1 = centers[e.m_v1][side];
      if (c0 * c1 <= 0) continue;
      TPointD c        = c0 + c1;
      const bool steep = std::abs(c.x) > std::abs(c.y);
      const bool inner =
          m_vertices[e.m_v0].m_inner[side] && m_vertices[e.m_v1].m_inner[side];
      (inner ? thinSegments : outerSegments)
          .push_back({points[e.m_v0] + c0, points[e.m_v1] + c1,
                      side == 0 ? e.m_left : e.m_right, steep});
    }
  thinSegments.insert(thinSegments.end(), outerSegments.begin(),
                      outerSegments.end());

  TRasterP out = m_ras->create(rect.getLx(), rect.getLy());
  if (TRaster32P out32 = out) {
    fillRows<TPixel32>(out32, crossings, rows);
    connectThinLines<TPixel32>(out32, thinSegments);
  } else if (TRasterCM32P outCM = out) {
    fillRows<TPixelCM32>(outCM, crossings, rows);
    connectThinLines<TPixelCM32>(outCM, thinSegments);
  } else if (TRasterGR8P outGR = out) {
    fillRows<TPixelGR8>(outGR, crossings, rows);
    connectThinLines<TPixelGR8>(outGR, thinSegments);
  }
  return out;
}
