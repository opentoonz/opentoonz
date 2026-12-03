#pragma once

#ifndef SHAPETWEENCOMMAND_H
#define SHAPETWEENCOMMAND_H

#include <vector>

#include <QString>

#include "toonz/tshapetween.h"
#include "toonz/txshcolumn.h"

class TXshLevelColumn;

//=============================================================================
//  Commands on live shape tweens (see toonz/tshapetween.h)
//-----------------------------------------------------------------------------

namespace ShapeTweenCmd {

//! Replaces the tweens of a column, as one undoable change.
void setShapeTweens(TXshLevelColumn *column,
                    const std::vector<TShapeTween> &tweens,
                    const QString &historyString);

//! Bakes what the shape tween cell shows as a new drawing of the level, which
//! the cells from \b row to key B then hold, and splits the tween there
//! (undoable). False if the cell is not a pose or hold of a valid tween.
bool convertToDrawing(int row, int col);

//! Asks to convert the current cell, as before drawing on it.
void askToConvert();

//! Whether Create Shape Tween would add or refit a tween in the selected cells
//! (or the current one): false when each range there already has its tween.
bool canCreate();

//! Reframe on \b step's for a selection inside shape tweens: when in each
//! column the rows \b r0 to \b r1 lie within one tween (key B's first row
//! included), sets those tweens to a pose every \b step frames (undoable) and
//! returns true. Otherwise changes nothing and returns false.
bool reframe(int r0, int c0, int r1, int c1, int step);

//! Native Reframe would collapse a shape tween's cells: when the rows \b r0 to
//! \b r1 of \b columns (with the cells holding row \b r1's drawing after it)
//! reach into a tween, warns and returns true.
bool refuseReframe(int r0, int r1, const std::vector<int> &columns);

}  // namespace ShapeTweenCmd

#endif  // SHAPETWEENCOMMAND_H
