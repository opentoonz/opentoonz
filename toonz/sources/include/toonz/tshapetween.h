#pragma once

#ifndef TSHAPETWEEN_INCLUDED
#define TSHAPETWEEN_INCLUDED

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "tgeometry.h"
#include "timage.h"
#include "tinbetween.h"
#include "tvectorimage.h"

#undef DVAPI
#undef DVVAR
#ifdef TOONZLIB_EXPORTS
#define DVAPI DV_EXPORT_API
#define DVVAR DV_EXPORT_VAR
#else
#define DVAPI DV_IMPORT_API
#define DVVAR DV_IMPORT_VAR
#endif

class TXsheet;
class TXshCell;
class TXshCellColumn;
class TXshLevelColumn;

//=============================================================================
//! A shape tween: a range of an xsheet column, from key drawing A to key
//! drawing B, whose in-between cells are generated live by the Inbetween
//! command's interpolation (TInbetween).
/*!
  The cells of the range keep holding drawing A; the tween is an overlay which
  makes their evaluation draw an in-between instead. The keys are not stored: A
  is the cell at \b m_startRow, B the cell at \b m_endRow.
*/
//=============================================================================

class DVAPI TShapeTween {
public:
  int m_startRow;  //!< Row of key A's first cell.
  int m_endRow;    //!< Row of key B (exclusive end of the range).
  TInbetween::TweenAlgorithm m_easing;
  bool m_retainConnections = false;
  //! Rows which repeat the previous pose; every other row is a pose.
  std::set<int> m_holds;

public:
  TShapeTween(int startRow = 0, int endRow = 0);

  bool contains(int row) const { return row >= m_startRow && row < m_endRow; }
  bool isHold(int row) const { return m_holds.count(row) > 0; }

  //! The row whose pose is shown at \b row (a row of the range): \b row itself,
  //! or the one a hold repeats. \b m_startRow stands for key A.
  int getPoseRow(int row) const;

  //! The eased position of the pose shown at \b row between A (0) and B (1).
  //! Holds don't change the position of the other poses.
  double getT(int row) const;

  //! Moves the whole tween by \b delta rows.
  void shift(int delta);
  //! Sets the rows \b row0 .. \b row1 which lie within the range to holds or
  //! poses.
  void setHolds(int row0, int row1, bool hold);
  //! Makes a pose every \b step rows from key A, the other rows holds.
  void setPoseStep(int step);

  //! The tweens of a column after rows are inserted: a tween moves down when
  //! cells are inserted above it, and stretches when they are inserted inside.
  static std::vector<TShapeTween> withRowsInserted(
      std::vector<TShapeTween> tweens, int row, int rowCount);
  //! The same for removed rows; a tween with no row left is dropped.
  static std::vector<TShapeTween> withRowsRemoved(
      const std::vector<TShapeTween> &tweens, int row, int rowCount);

  bool operator==(const TShapeTween &other) const;
  bool operator!=(const TShapeTween &other) const { return !(*this == other); }

  //! The tweens of a column in one string, as saved in scene files.
  static std::string toString(const std::vector<TShapeTween> &tweens);
  //! Reads \b toString's format.
  static std::vector<TShapeTween> fromString(const std::string &str);
};

//=============================================================================

namespace ShapeTweens {

//! Saves the tweens of the columns an undoable cell edit changes. Restoring
//! gives each column back exactly the tweens it had.
class DVAPI ColumnSnapshot {
  struct Entry {
    int column;
    std::vector<TShapeTween> tweens;
  };
  std::vector<Entry> m_entries;

public:
  void capture(const TXsheet *xsh, int column);
  void capture(const TXsheet *xsh, int firstColumn, int lastColumn);
  void restore(TXsheet *xsh) const;
  int memorySize() const;
};

//! Whether the range of the tween still holds one Toonz Vector drawing followed
//! by another of the same level. An invalid tween shows drawing A.
DVAPI bool isValid(const TXshCellColumn *column, const TShapeTween &tween);

//! The range a new tween would span from the cell at \b row: all the cells
//! around it holding the same drawing, followed by the key B. False if they
//! don't make a valid tween.
DVAPI bool findRange(const TXshCellColumn *column, int row, int &startRow,
                     int &endRow);

//! The in-between \b tween shows at \b row between the drawings of the cells
//! \b a and \b b, whatever the xsheet holds now; empty for a key row or when
//! none can be made. The image is shared: don't modify it.
DVAPI TImageP generate(const TXshCell &a, const TXshCell &b,
                       const TShapeTween &tween, int row);

//! An estimate of the memory held by \b tweens, for undo sizes.
DVAPI int memorySize(const std::vector<TShapeTween> &tweens);

//! An estimate of the memory held by \b image, for undo sizes: the control
//! points of a Toonz Vector drawing's strokes, and its regions. Zero for other
//! images.
DVAPI int imageMemorySize(const TImageP &image);

//! The generated frame the column shows at \b row, or an empty pointer when the
//! cell shows its own drawing. The image is shared: don't modify it.
DVAPI TImageP getTweenedImage(const TXshLevelColumn *column, int row);
DVAPI TImageP getTweenedImage(const TXsheet *xsh, int row, int col);

//! A string identifying the generated frame shown at \b row (changing with the
//! keys, the settings and the position), empty when there is none. For render
//! cache aliases.
DVAPI std::string getFrameAlias(const TXshLevelColumn *column, int row);

//! Set while a tool drags over a viewer: the frames shown on the main thread
//! stay as they were rather than being made anew as the drag edits a key.
//! Returns whether such frames were shown since it was last set, in which case
//! the viewers should be redrawn once the drag ends.
DVAPI bool setEditing(bool on);

//! While one is open on a thread, the keys' signatures are worked out there
//! once rather than for each frame looked up. For a pass that shows many
//! frames and edits no drawing, like drawing a viewer.
class DVAPI KeyScope {
public:
  KeyScope();
  ~KeyScope();
  KeyScope(const KeyScope &)            = delete;
  KeyScope &operator=(const KeyScope &) = delete;
};

//! Whether two rows of a column show the same image: the same cell, and the
//! same pose if either is generated.
DVAPI bool showSameImage(const TXsheet *xsh, int row0, int row1, int col);

//! Whether the cell is a pose or a hold of a valid tween: an edit of its
//! drawing would reach key A.
DVAPI bool isTweenCell(const TXsheet *xsh, int row, int col);

//! The rows whose cells change with the cell at \b row, as by a drawing
//! substitution: all the cells of key A when the row lies in a tween whose
//! cells all still hold it, even if key B is the same drawing; or else the row
//! alone. \b endRow is exclusive.
DVAPI void getKeyRows(const TXsheet *xsh, int row, int col, int &startRow,
                      int &endRow);

//! The tweens which replace \b tween once the cell at \b row holds a drawing
//! of its own: one from key A to it and one from it to key B (those with
//! in-between rows left), each keeping the settings.
DVAPI std::vector<TShapeTween> split(const TShapeTween &tween, int row);

//! A stroke of a tween's other key: the one the next stroke drawn on this key
//! pairs with.
struct PairStroke {
  TVectorImageP m_image;  //!< The other key.
  int m_row;              //!< The other key's row.
  int m_index;            //!< The stroke in it.
};

//! The pair strokes of the cell at \b row, for each valid tween it is key A
//! (its first row) or key B of, when the other key has a stroke there.
DVAPI std::vector<PairStroke> getPairStrokes(const TXsheet *xsh, int row,
                                             int col);

//! A hash of everything of a drawing an in-between depends on: it changes with
//! any edit to its strokes, fills or groups.
DVAPI std::uint64_t getSignature(const TVectorImageP &img);

}  // namespace ShapeTweens

#endif  // TSHAPETWEEN_INCLUDED
