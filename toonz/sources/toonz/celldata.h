#pragma once

#ifndef CELLDATA_INCLUDED
#define CELLDATA_INCLUDED

#include "toonzqt/dvmimedata.h"

#include "toonz/txshcell.h"
#include "toonz/tshapetween.h"
#include "tsound.h"

//=============================================================================
// forward declarations
class TXsheet;
class TXshColumn;

//=============================================================================
// TCellData
//-----------------------------------------------------------------------------

class TCellData final : public DvMimeData {
public:
  //! A shape tween reaching into the copied cells, its rows counted from the
  //! first copied one, with the cells of its keys.
  struct CopiedTween {
    TShapeTween tween;
    TXshCell a, b;
    bool valid;  //!< Whether it generated frames when copied
  };

private:
  std::vector<TXshCell> m_cells;
  int m_rowCount, m_colCount;
  std::vector<std::vector<CopiedTween>> m_tweens;  // per column

public:
  TCellData();
  TCellData(const TCellData *src);
  ~TCellData();

  int getRowCount() const { return m_rowCount; }
  int getColCount() const { return m_colCount; }
  int getCellCount() const { return m_cells.size(); }

  const TXshCell getCell(int index) const { return m_cells[index]; }
  const TXshCell getCell(int row, int col) const;

  TCellData *clone() const override { return new TCellData(this); }

  // data <- xsh
  void setCells(TXsheet *xsh, int r0, int c0, int r1, int c1);

  // data -> xsh;
  /*! If insert == true insert cells and shift old one.
If column type don't match (sound vs not sound) don't set column cells.
If doZeraryClone == true clone zerary cells fx.
If skipEmptyCells == false do not skip setting empty cells in data*/
  bool getCells(TXsheet *xsh, int r0, int c0, int &r1, int &c1,
                bool insert = true, bool doZeraryClone = true,
                bool skipEmptyCells = true) const;

  // Paste only cell numbers.
  // As a special behavior, enable to copy one column and paste into
  // multiple columns.
  bool getNumbers(TXsheet *xsh, int r0, int c0, int &r1, int &c1) const;

  //! Return true if cell in TCellData can be set in \b xsh xsheet.
  bool canChange(TXsheet *xsh, int c0) const;

  // This is used when pasting duplicate frames
  void replaceCells(std::vector<TXshCell> newCells) { m_cells = newCells; }

  const std::vector<CopiedTween> &getTweens(int col) const {
    return m_tweens[col];
  }
  bool hasTweens() const;
  //! Forgets the shape tweens: what remains pastes as plain cells.
  void clearTweens();

protected:
  bool canChange(TXshColumn *column, int index) const;
  void cloneZeraryFx(int index, std::vector<TXshCell> &cells) const;
};

#endif
