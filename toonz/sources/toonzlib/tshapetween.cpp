

#include "toonz/tshapetween.h"

// TnzLib includes
#include "toonz/txsheet.h"
#include "toonz/txshcell.h"
#include "toonz/txshlevelcolumn.h"
#include "toonz/txshleveltypes.h"
#include "toonz/txshsimplelevel.h"

// TnzCore includes
#include "tregion.h"
#include "tstroke.h"
#include "tvectorimage.h"

// Qt includes
#include <QCoreApplication>
#include <QMutex>
#include <QMutexLocker>
#include <QThread>

// STD includes
#include <algorithm>
#include <atomic>
#include <cstring>
#include <iomanip>
#include <limits>
#include <list>
#include <locale>
#include <memory>
#include <sstream>

//=============================================================================
//    TShapeTween
//=============================================================================

namespace {

const char *const FormatVersion = "v1";
const char *const EasingNames[] = {"linear", "easeIn", "easeOut", "easeInOut"};
std::vector<std::string> splitString(const std::string &str, char separator) {
  std::vector<std::string> out;
  std::istringstream is(str);
  std::string part;
  while (std::getline(is, part, separator)) out.push_back(part);
  return out;
}

template <int N>
int indexOf(const char *const (&names)[N], const std::string &name) {
  for (int i = 0; i < N; ++i)
    if (name == names[i]) return i;
  return 0;
}

}  // namespace

//-----------------------------------------------------------------------------

TShapeTween::TShapeTween(int startRow, int endRow)
    : m_startRow(startRow)
    , m_endRow(endRow)
    , m_easing(TInbetween::LinearInterpolation) {}

//-----------------------------------------------------------------------------

int TShapeTween::getPoseRow(int row) const {
  while (row > m_startRow && isHold(row)) --row;
  return std::max(row, m_startRow);
}

//-----------------------------------------------------------------------------

double TShapeTween::getT(int row) const {
  if (m_endRow <= m_startRow) return 0.0;
  double t = double(getPoseRow(row) - m_startRow) / (m_endRow - m_startRow);
  t        = std::max(0.0, std::min(t, 1.0));
  return TInbetween::interpolation(t, m_easing);
}

//-----------------------------------------------------------------------------

void TShapeTween::shift(int delta) {
  m_startRow += delta;
  m_endRow += delta;
  std::set<int> holds;
  for (int row : m_holds) holds.insert(row + delta);
  m_holds.swap(holds);
}

//-----------------------------------------------------------------------------

void TShapeTween::setHolds(int row0, int row1, bool hold) {
  row0 = std::max(row0, m_startRow + 1);
  row1 = std::min(row1, m_endRow - 1);
  for (int row = row0; row <= row1; ++row)
    if (hold)
      m_holds.insert(row);
    else
      m_holds.erase(row);
}

//-----------------------------------------------------------------------------

void TShapeTween::setPoseStep(int step) {
  m_holds.clear();
  for (int row = m_startRow + 1; row < m_endRow; ++row)
    if (step > 1 && (row - m_startRow) % step != 0) m_holds.insert(row);
}

//-----------------------------------------------------------------------------

std::vector<TShapeTween> TShapeTween::withRowsInserted(
    std::vector<TShapeTween> tweens, int row, int rowCount) {
  for (TShapeTween &tween : tweens) {
    if (tween.m_startRow >= row) tween.m_startRow += rowCount;
    // Key B's cell moves with the rows from it on
    if (tween.m_endRow >= row) tween.m_endRow += rowCount;
    std::set<int> holds;
    for (int hold : tween.m_holds)
      holds.insert(hold >= row ? hold + rowCount : hold);
    tween.m_holds.swap(holds);
  }
  return tweens;
}

//-----------------------------------------------------------------------------

std::vector<TShapeTween> TShapeTween::withRowsRemoved(
    const std::vector<TShapeTween> &tweens, int row, int rowCount) {
  auto moved = [row, rowCount](int r) {
    return r < row ? r : r >= row + rowCount ? r - rowCount : row;
  };
  std::vector<TShapeTween> out;
  for (TShapeTween tween : tweens) {
    tween.m_startRow = moved(tween.m_startRow);
    tween.m_endRow   = moved(tween.m_endRow);
    if (tween.m_endRow <= tween.m_startRow) continue;
    std::set<int> holds;
    for (int hold : tween.m_holds) {
      if (hold >= row && hold < row + rowCount) continue;
      int r = moved(hold);
      if (r > tween.m_startRow && r < tween.m_endRow) holds.insert(r);
    }
    tween.m_holds.swap(holds);
    out.push_back(tween);
  }
  return out;
}

//-----------------------------------------------------------------------------

bool TShapeTween::operator==(const TShapeTween &other) const {
  return m_startRow == other.m_startRow && m_endRow == other.m_endRow &&
         m_easing == other.m_easing &&
         m_retainConnections == other.m_retainConnections &&
         m_holds == other.m_holds;
}

//-----------------------------------------------------------------------------

std::string TShapeTween::toString(const std::vector<TShapeTween> &tweens) {
  std::ostringstream os;
  os.imbue(std::locale::classic());
  os << FormatVersion;
  for (const TShapeTween &tween : tweens) {
    os << '|' << tween.m_startRow << ',' << tween.m_endRow << ','
       << EasingNames[tween.m_easing];
    if (!tween.m_holds.empty()) {
      os << ";h=";
      const char *space = "";
      for (int row : tween.m_holds) os << space << row, space = " ";
    }
    if (tween.m_retainConnections) os << ";c=1";
  }
  return os.str();
}

//-----------------------------------------------------------------------------

std::vector<TShapeTween> TShapeTween::fromString(const std::string &str) {
  std::vector<TShapeTween> tweens;
  std::vector<std::string> parts = splitString(str, '|');
  if (parts.empty() || parts[0] != FormatVersion) return tweens;

  for (size_t i = 1; i < parts.size(); ++i) {
    std::vector<std::string> fields = splitString(parts[i], ';');
    if (fields.empty()) continue;
    std::vector<std::string> head = splitString(fields[0], ',');
    if (head.size() < 3) continue;

    TShapeTween tween;
    std::istringstream rows(head[0] + ' ' + head[1]);
    rows.imbue(std::locale::classic());
    if (!(rows >> tween.m_startRow >> tween.m_endRow) || tween.m_startRow < 0 ||
        tween.m_endRow <= tween.m_startRow)
      continue;
    tween.m_easing = TInbetween::TweenAlgorithm(indexOf(EasingNames, head[2]));

    for (size_t f = 1; f < fields.size(); ++f) {
      if (fields[f].size() < 2 || fields[f][1] != '=') continue;
      std::istringstream is(fields[f].substr(2));
      is.imbue(std::locale::classic());
      if (fields[f][0] == 'h') {
        int row;
        while (is >> row)
          if (row > tween.m_startRow && row < tween.m_endRow)
            tween.m_holds.insert(row);
      } else if (fields[f] == "c=1") {
        tween.m_retainConnections = true;
      }
    }
    tweens.push_back(tween);
  }
  return tweens;
}

void ShapeTweens::ColumnSnapshot::capture(const TXsheet *xsh, int column) {
  if (column < 0) return;
  // A column without tweens is saved too: restoring it removes any tween an
  // edit left there.
  TXshColumn *xshColumn   = xsh->getColumn(column);
  const auto *levelColumn = xshColumn ? xshColumn->getLevelColumn() : nullptr;
  m_entries.push_back({column, levelColumn ? levelColumn->getShapeTweens()
                                           : std::vector<TShapeTween>()});
}

void ShapeTweens::ColumnSnapshot::capture(const TXsheet *xsh, int firstColumn,
                                          int lastColumn) {
  for (int column = firstColumn; column <= lastColumn; ++column)
    capture(xsh, column);
}

void ShapeTweens::ColumnSnapshot::restore(TXsheet *xsh) const {
  for (const Entry &entry : m_entries) {
    TXshColumn *column = xsh->getColumn(entry.column);
    if (auto *levelColumn = column ? column->getLevelColumn() : nullptr)
      levelColumn->setShapeTweens(entry.tweens);
  }
}

int ShapeTweens::ColumnSnapshot::memorySize() const {
  size_t bytes = m_entries.capacity() * sizeof(Entry);
  for (const Entry &entry : m_entries)
    bytes += ShapeTweens::memorySize(entry.tweens);
  return static_cast<int>(bytes);
}

int ShapeTweens::memorySize(const std::vector<TShapeTween> &tweens) {
  size_t bytes = tweens.capacity() * sizeof(TShapeTween);
  // A node of the holds' set: the row, three links and its color
  for (const TShapeTween &tween : tweens)
    bytes += tween.m_holds.size() * (sizeof(int) + 3 * sizeof(void *));
  return static_cast<int>(bytes);
}

int ShapeTweens::imageMemorySize(const TImageP &image) {
  TVectorImageP vi = image;
  if (!vi) return 0;
  size_t bytes = sizeof(TVectorImage);
  for (UINT i = 0; i < vi->getStrokeCount(); ++i)
    bytes += sizeof(TStroke) +
             vi->getStroke(i)->getControlPointCount() * sizeof(TThickPoint);
  bytes += vi->getRegionCount() * sizeof(TRegion);
  return static_cast<int>(
      std::min(bytes, size_t((std::numeric_limits<int>::max)())));
}

//=============================================================================
//    Evaluation
//=============================================================================

namespace {

//! Values by key, at most \b capacity of them, the one used least recently
//! dropped first. Small enough to search in order.
template <class Value>
class Cache {
  typedef std::list<std::pair<std::string, Value>> List;

  List m_items;  // most recently used first
  const size_t m_capacity;
  QMutex m_mutex;

  typename List::iterator find(const std::string &key) {
    return std::find_if(m_items.begin(), m_items.end(),
                        [&key](const auto &item) { return item.first == key; });
  }

public:
  explicit Cache(size_t capacity) : m_capacity(capacity) {}

  Value get(const std::string &key) {
    QMutexLocker lock(&m_mutex);
    auto it = find(key);
    if (it == m_items.end()) return Value();
    m_items.splice(m_items.begin(), m_items, it);
    return it->second;
  }

  //! Removes a value under \b key and returns it, for one user at a time.
  Value take(const std::string &key) {
    QMutexLocker lock(&m_mutex);
    auto it = find(key);
    if (it == m_items.end()) return Value();
    Value value = std::move(it->second);
    m_items.erase(it);
    return value;
  }

  //! Adds \b value under \b key, replacing the one there unless \b replace is
  //! false.
  void put(const std::string &key, Value value, bool replace = true) {
    QMutexLocker lock(&m_mutex);
    if (replace) {
      auto it = find(key);
      if (it != m_items.end()) m_items.erase(it);
    }
    m_items.emplace_front(key, std::move(value));
    while (m_items.size() > m_capacity) m_items.pop_back();
  }
};

//! Generated frames, by what they depend on.
Cache<TImageP> &frameCache() {
  static Cache<TImageP> cache(128);
  return cache;
}

//! The in-betweeners of recent key pairs: setting one up is a good part of
//! the work of a frame, and the same for all frames of a tween. Each holds a
//! copy of both keys, so few are kept; a thread takes one while it uses it.
Cache<std::unique_ptr<TInbetween>> &inbetweenCache() {
  static Cache<std::unique_ptr<TInbetween>> cache(4);
  return cache;
}

//! The frames last shown on the main thread, by the keys' images rather than
//! their contents: what is shown while a drag edits a key.
Cache<TImageP> &shownFrames() {
  static Cache<TImageP> cache(128);
  return cache;
}

std::atomic<bool> editing(false), editedFramesShown(false);

bool isMainThread() {
  QCoreApplication *app = QCoreApplication::instance();
  return app && QThread::currentThread() == app->thread();
}

//! The signatures of the keys met in this thread's open KeyScopes. The images
//! are held so that none is freed and another made at its address meanwhile.
struct KeySignatures {
  int scopes = 0;
  std::vector<std::pair<TVectorImageP, std::uint64_t>> known;
};
thread_local KeySignatures keySignatures;

std::uint64_t keySignature(const TVectorImageP &img) {
  KeySignatures &keys = keySignatures;
  if (!keys.scopes) return ShapeTweens::getSignature(img);
  // A drawing pass meets few keys: a search in order is enough
  for (const auto &known : keys.known)
    if (known.first == img) return known.second;
  std::uint64_t signature = ShapeTweens::getSignature(img);
  keys.known.emplace_back(img, signature);
  return signature;
}

//-----------------------------------------------------------------------------

//! What a generated cell depends on.
struct Pose {
  TVectorImageP a, b;
  double t;
  bool retainConnections;

  //! What the in-betweener depends on: the keys' contents and the settings.
  std::string pairKey() const {
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << keySignature(a) << ',' << keySignature(b) << ','
       << static_cast<const void *>(a->getPalette())
       << ",c=" << retainConnections;
    return os.str();
  }

  //! The frame's key: the in-betweener's and the position.
  static std::string frameKey(const std::string &pairKey, double t) {
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::setprecision(17) << pairKey << ",t=" << t;
    return os.str();
  }

  //! The same, by the keys' images: cheap, but blind to their edits.
  std::string shownKey() const {
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::setprecision(17) << static_cast<const void *>(a.getPointer())
       << ',' << static_cast<const void *>(b.getPointer()) << ','
       << static_cast<const void *>(a->getPalette())
       << ",c=" << retainConnections << ",t=" << t;
    return os.str();
  }
};

//! The pose \b tween shows at \b poseRow between the drawings of two cells.
bool makePose(const TXshCell &cellA, const TXshCell &cellB,
              const TShapeTween &tween, int poseRow, Pose &pose) {
  TXshSimpleLevel *slA = cellA.getSimpleLevel();
  TXshSimpleLevel *slB = cellB.getSimpleLevel();
  if (!slA || !slB || poseRow == tween.m_startRow) return false;
  pose.a = slA->getFrame(cellA.m_frameId, false);
  pose.b = slB->getFrame(cellB.m_frameId, false);
  if (!pose.a || !pose.b) return false;
  pose.t                 = tween.getT(poseRow);
  pose.retainConnections = tween.m_retainConnections;
  return true;
}

//! The pose the column shows at \b row.
bool findPose(const TXshLevelColumn *column, int row, Pose &pose) {
  if (!column) return false;
  const TShapeTween *tween = column->getShapeTween(row);
  if (!tween) return false;
  const int poseRow = tween->getPoseRow(row);
  if (poseRow == tween->m_startRow || !ShapeTweens::isValid(column, *tween))
    return false;
  return makePose(column->getCell(tween->m_startRow),
                  column->getCell(tween->m_endRow), *tween, poseRow, pose);
}

//! The in-between of a pose, as the Inbetween command makes it: strokes paired
//! by their order, extra ones dropped, regions recomputed and colored.
TImageP poseImage(const Pose &pose) {
  // While a drag edits a key, the viewers keep the frames they showed rather
  // than making them anew at each step: one can take far longer than a step.
  const bool shown = isMainThread();
  std::string shownKey;
  if (shown) {
    shownKey = pose.shownKey();
    if (editing) {
      TImageP frame = shownFrames().get(shownKey);
      if (frame) {
        editedFramesShown = true;
        return frame;
      }
    }
  }

  const std::string pairKey  = pose.pairKey();
  const std::string frameKey = Pose::frameKey(pairKey, pose.t);
  TImageP frame              = frameCache().get(frameKey);
  if (!frame) {
    std::unique_ptr<TInbetween> inbetween = inbetweenCache().take(pairKey);
    if (!inbetween) {
      // TInbetween changes its drawings: work on copies.
      auto copy = [](const TVectorImageP &source) {
        QMutexLocker lock(source->getMutex());
        return TVectorImageP(source->clone());
      };
      TVectorImageP a = copy(pose.a), b = copy(pose.b);
      if (a->getStrokeCount() == 0 || b->getStrokeCount() == 0)
        return TImageP();
      inbetween.reset(new TInbetween(a, b));
      inbetween->setRetainConnections(pose.retainConnections);
    }
    frame = TImageP(inbetween->tween(pose.t).getPointer());
    // Threads making frames of the same tween each keep their own
    inbetweenCache().put(pairKey, std::move(inbetween), false);
    if (frame) frameCache().put(frameKey, frame);
  }
  if (shown && frame) shownFrames().put(shownKey, frame);
  return frame;
}

//-----------------------------------------------------------------------------

void hashWord(std::uint64_t &hash, std::uint64_t word) {
  // FNV-1a, a word at a time.
  hash = (hash ^ word) * 1099511628211ull;
}

void hashDouble(std::uint64_t &hash, double value) {
  std::uint64_t bits;
  std::memcpy(&bits, &value, sizeof(bits));
  hashWord(hash, bits);
}

void hashRegion(std::uint64_t &hash, const TRegion &region) {
  hashWord(hash, std::uint64_t(region.getStyle()));
  hashWord(hash, std::uint64_t(region.getEdgeCount()));
  for (UINT i = 0; i < region.getEdgeCount(); ++i) {
    const TEdge *e = region.getEdge(i);
    hashWord(hash, std::uint64_t(e->m_index));
    hashDouble(hash, e->m_w0);
    hashDouble(hash, e->m_w1);
  }
  hashWord(hash, std::uint64_t(region.getSubregionCount()));
  for (UINT i = 0; i < region.getSubregionCount(); ++i)
    hashRegion(hash, *region.getSubregion(i));
}

}  // namespace

//-----------------------------------------------------------------------------

std::uint64_t ShapeTweens::getSignature(const TVectorImageP &img) {
  std::uint64_t hash = 14695981039346656037ull;
  if (!img) return hash;

  QMutexLocker lock(img->getMutex());
  img->recomputeRegionsIfNeeded();
  img->findRegions();

  hashWord(hash, std::uint64_t(img->getStrokeCount()));
  for (UINT i = 0; i < img->getStrokeCount(); ++i) {
    const TStroke *s = img->getStroke(i);
    hashWord(hash, std::uint64_t(s->getStyle()));
    hashWord(hash, std::uint64_t(s->isSelfLoop()));
    // Ungrouped strokes can share a group with the previous one: the common
    // depth alone misses grouping them
    hashWord(hash, std::uint64_t(img->getCommonGroupDepth(i, i ? i - 1 : 0)));
    hashWord(hash, std::uint64_t(img->getGroupDepth(i)));
    const auto &outline = s->outlineOptions();
    hashWord(hash, outline.m_capStyle);
    hashWord(hash, outline.m_joinStyle);
    hashDouble(hash, outline.m_miterLower);
    hashDouble(hash, outline.m_miterUpper);
    hashWord(hash, std::uint64_t(outline.m_patternFrameOffset));
    hashWord(hash, std::uint64_t(outline.m_patternFrameStep));
    hashWord(hash, std::uint64_t(s->getControlPointCount()));
    for (int c = 0; c < s->getControlPointCount(); ++c) {
      TThickPoint p = s->getControlPoint(c);
      hashDouble(hash, p.x);
      hashDouble(hash, p.y);
      hashDouble(hash, p.thick);
    }
  }
  hashWord(hash, std::uint64_t(img->getRegionCount()));
  for (UINT i = 0; i < img->getRegionCount(); ++i)
    hashRegion(hash, *img->getRegion(i));
  return hash;
}

//-----------------------------------------------------------------------------

bool ShapeTweens::isValid(const TXshCellColumn *column,
                          const TShapeTween &tween) {
  if (!column || tween.m_startRow < 0 || tween.m_endRow <= tween.m_startRow)
    return false;

  const TXshCell a    = column->getCell(tween.m_startRow);
  const TXshCell b    = column->getCell(tween.m_endRow);
  TXshSimpleLevel *sl = a.getSimpleLevel();
  // Stop frames are not drawings of the level: isFid refuses them.
  if (!sl || sl->getType() != PLI_XSHLEVEL || b.m_level != a.m_level ||
      b.m_frameId == a.m_frameId || !sl->isFid(a.m_frameId) ||
      !sl->isFid(b.m_frameId))
    return false;

  for (int row = tween.m_startRow + 1; row < tween.m_endRow; ++row)
    if (column->getCell(row) != a) return false;
  return true;
}

//-----------------------------------------------------------------------------

bool ShapeTweens::findRange(const TXshCellColumn *column, int row,
                            int &startRow, int &endRow) {
  if (!column || row < 0) return false;
  const TXshCell cell = column->getCell(row);
  if (cell.isEmpty()) return false;
  startRow = endRow = row;
  while (startRow > 0 && column->getCell(startRow - 1) == cell) --startRow;
  while (column->getCell(endRow) == cell) ++endRow;
  return isValid(column, TShapeTween(startRow, endRow));
}

//-----------------------------------------------------------------------------

TImageP ShapeTweens::generate(const TXshCell &a, const TXshCell &b,
                              const TShapeTween &tween, int row) {
  Pose pose;
  const int poseRow = tween.getPoseRow(row);
  return makePose(a, b, tween, poseRow, pose) ? poseImage(pose) : TImageP();
}

//-----------------------------------------------------------------------------

TImageP ShapeTweens::getTweenedImage(const TXshLevelColumn *column, int row) {
  Pose pose;
  return findPose(column, row, pose) ? poseImage(pose) : TImageP();
}

//-----------------------------------------------------------------------------

TImageP ShapeTweens::getTweenedImage(const TXsheet *xsh, int row, int col) {
  if (!xsh || col < 0) return TImageP();
  TXshColumn *column = xsh->getColumn(col);
  return column ? getTweenedImage(column->getLevelColumn(), row) : TImageP();
}

//-----------------------------------------------------------------------------

std::string ShapeTweens::getFrameAlias(const TXshLevelColumn *column, int row) {
  Pose pose;
  return findPose(column, row, pose)
             ? "tween(" + Pose::frameKey(pose.pairKey(), pose.t) + ")"
             : std::string();
}

//-----------------------------------------------------------------------------

bool ShapeTweens::setEditing(bool on) {
  editing = on;
  return editedFramesShown.exchange(false);
}

//-----------------------------------------------------------------------------

ShapeTweens::KeyScope::KeyScope() { ++keySignatures.scopes; }

ShapeTweens::KeyScope::~KeyScope() {
  if (--keySignatures.scopes == 0) keySignatures.known.clear();
}

//-----------------------------------------------------------------------------

bool ShapeTweens::isTweenCell(const TXsheet *xsh, int row, int col) {
  TXshColumn *column        = xsh && col >= 0 ? xsh->getColumn(col) : nullptr;
  const TXshLevelColumn *lc = column ? column->getLevelColumn() : nullptr;
  const TShapeTween *tween  = lc ? lc->getShapeTween(row) : nullptr;
  return tween && row > tween->m_startRow && isValid(lc, *tween);
}

void ShapeTweens::getKeyRows(const TXsheet *xsh, int row, int col,
                             int &startRow, int &endRow) {
  TXshColumn *column        = xsh && col >= 0 ? xsh->getColumn(col) : nullptr;
  const TXshLevelColumn *lc = column ? column->getLevelColumn() : nullptr;
  const TShapeTween *tween  = lc ? lc->getShapeTween(row) : nullptr;
  startRow                  = row;
  endRow                    = row + 1;
  if (!tween) return;
  // The cells decide, not the tween's validity: that is lost while key A is the
  // same drawing as B, as when a substitution passes through it
  const TXshCell a = lc->getCell(tween->m_startRow);
  if (a.isEmpty()) return;
  for (int r = tween->m_startRow + 1; r < tween->m_endRow; ++r)
    if (lc->getCell(r) != a) return;
  startRow = tween->m_startRow;
  endRow   = tween->m_endRow;
}

//-----------------------------------------------------------------------------

std::vector<ShapeTweens::PairStroke> ShapeTweens::getPairStrokes(
    const TXsheet *xsh, int row, int col) {
  std::vector<PairStroke> pairs;
  TXshColumn *column        = xsh && col >= 0 ? xsh->getColumn(col) : nullptr;
  const TXshLevelColumn *lc = column ? column->getLevelColumn() : nullptr;
  if (!lc) return pairs;

  auto drawing = [&](int r) {
    TXshCell cell       = lc->getCell(r);
    TXshSimpleLevel *sl = cell.getSimpleLevel();
    return sl ? TVectorImageP(sl->getFrame(cell.m_frameId, false))
              : TVectorImageP();
  };

  for (const TShapeTween &tween : lc->getShapeTweens()) {
    if (row != tween.m_startRow && row != tween.m_endRow) continue;
    if (!isValid(lc, tween)) continue;
    int otherRow =
        (row == tween.m_startRow) ? tween.m_endRow : tween.m_startRow;
    TVectorImageP here = drawing(row), other = drawing(otherRow);
    if (!here || !other) continue;
    int index = here->getStrokeCount();
    if (index < (int)other->getStrokeCount())
      pairs.push_back({other, otherRow, index});
  }
  return pairs;
}

//-----------------------------------------------------------------------------

std::vector<TShapeTween> ShapeTweens::split(const TShapeTween &tween, int row) {
  TShapeTween left = tween, right = tween;
  left.m_endRow    = row;
  right.m_startRow = row;
  left.m_holds.erase(left.m_holds.lower_bound(row), left.m_holds.end());
  right.m_holds.erase(right.m_holds.begin(), right.m_holds.upper_bound(row));

  std::vector<TShapeTween> out;
  if (left.m_endRow - left.m_startRow > 1) out.push_back(left);
  if (right.m_endRow - right.m_startRow > 1) out.push_back(right);
  return out;
}

//-----------------------------------------------------------------------------

bool ShapeTweens::showSameImage(const TXsheet *xsh, int row0, int row1,
                                int col) {
  if (xsh->getCell(row0, col) != xsh->getCell(row1, col)) return false;
  TXshColumn *column        = xsh->getColumn(col);
  const TXshLevelColumn *lc = column ? column->getLevelColumn() : nullptr;
  if (!lc) return true;
  // The row whose pose is generated, -1 where the cell shows its drawing.
  auto shownPose = [lc](int row) {
    const TShapeTween *tween = lc->getShapeTween(row);
    if (!tween || !isValid(lc, *tween)) return -1;
    int pose = tween->getPoseRow(row);
    return pose == tween->m_startRow ? -1 : pose;
  };
  return shownPose(row0) == shownPose(row1);
}
