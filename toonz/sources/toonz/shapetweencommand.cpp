

#include "shapetweencommand.h"

// Tnz6 includes
#include "tapp.h"
#include "menubarcommandids.h"
#include "cellselection.h"
#include "celldata.h"
#include "cellkeyframedata.h"
#include "historytypes.h"

// TnzQt includes
#include "toonzqt/dvdialog.h"
#include "toonzqt/dvmimedata.h"
#include "toonzqt/icongenerator.h"
#include "toonzqt/menubarcommand.h"
#include "toonzqt/tselectionhandle.h"

// TnzLib includes
#include "toonz/preferences.h"
#include "toonz/sceneproperties.h"
#include "toonz/tcolumnhandle.h"
#include "toonz/tframehandle.h"
#include "toonz/toonzscene.h"
#include "toonz/tscenehandle.h"
#include "toonz/txshcell.h"
#include "toonz/txsheet.h"
#include "toonz/txsheethandle.h"
#include "toonz/txshlevelcolumn.h"
#include "toonz/txshlevelhandle.h"
#include "toonz/txshsimplelevel.h"

// TnzTools includes
#include "tools/toolutils.h"

// TnzCore includes
#include "tundo.h"

// Qt includes
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QMainWindow>
#include <QPushButton>

#include <algorithm>
#include <limits>
#include <map>
#include <memory>

//=============================================================================

namespace {

void notifyTweensChanged() {
  TApp *app = TApp::instance();
  app->getCurrentXsheet()->notifyXsheetChanged();
  app->getCurrentScene()->setDirtyFlag(true);
}

//-----------------------------------------------------------------------------

class ShapeTweensUndo final : public TUndo {
  TXshColumnP m_column;
  std::vector<TShapeTween> m_before, m_after;
  QString m_historyString;

public:
  ShapeTweensUndo(TXshLevelColumn *column,
                  const std::vector<TShapeTween> &before,
                  const std::vector<TShapeTween> &after,
                  const QString &historyString)
      : m_column(column)
      , m_before(before)
      , m_after(after)
      , m_historyString(historyString) {}

  void set(const std::vector<TShapeTween> &tweens) const {
    m_column->getLevelColumn()->setShapeTweens(tweens);
    notifyTweensChanged();
  }
  void undo() const override { set(m_before); }
  void redo() const override { set(m_after); }

  int getSize() const override {
    return sizeof(*this) +
           int((m_before.size() + m_after.size()) * sizeof(TShapeTween));
  }
  QString getHistoryString() override { return m_historyString; }
  int getHistoryType() override { return HistoryType::Xsheet; }
};

//-----------------------------------------------------------------------------

//! The selected cells, or else the current one.
void getTargetCells(int &r0, int &c0, int &r1, int &c1) {
  TApp *app                 = TApp::instance();
  TCellSelection *selection = dynamic_cast<TCellSelection *>(
      app->getCurrentSelection()->getSelection());
  if (selection && !selection->isEmpty()) {
    selection->getSelectedCells(r0, c0, r1, c1);
    c0 = std::max(c0, 0);
  } else {
    r0 = r1 = app->getCurrentFrame()->getFrame();
    c0 = c1 = app->getCurrentColumn()->getColumnIndex();
  }
}

TXshLevelColumn *levelColumn(int col) {
  TXsheet *xsh       = TApp::instance()->getCurrentXsheet()->getXsheet();
  TXshColumn *column = col >= 0 ? xsh->getColumn(col) : nullptr;
  return column ? column->getLevelColumn() : nullptr;
}

//! Finds the next valid drawing run touched by the selection. findRange also
//! returns the end of a non-empty but invalid run, so failed runs are skipped
//! in one step instead of rescanning each held row.
bool nextShapeTweenCandidate(TXshLevelColumn *column, int r1, int &row,
                             TShapeTween &candidate) {
  while (row <= r1) {
    int start = row, end = row + 1;
    bool valid = ShapeTweens::findRange(column, row, start, end);
    row        = end;
    if (valid) {
      candidate = TShapeTween(start, end);
      return true;
    }
  }
  return false;
}

//! Merges sorted, non-overlapping candidates with the column's sorted tweens.
//! Exact existing ranges retain their settings; other overlaps are replaced.
std::vector<TShapeTween> mergeShapeTweenCandidates(
    const std::vector<TShapeTween> &existing,
    const std::vector<TShapeTween> &candidates) {
  std::vector<TShapeTween> merged;
  merged.reserve(existing.size() + candidates.size());
  size_t i = 0, j = 0;
  while (i < existing.size() && j < candidates.size()) {
    const TShapeTween &old       = existing[i];
    const TShapeTween &candidate = candidates[j];
    if (old.m_endRow <= candidate.m_startRow) {
      merged.push_back(old);
      ++i;
    } else if (candidate.m_endRow <= old.m_startRow) {
      merged.push_back(candidate);
      ++j;
    } else if (old.m_startRow == candidate.m_startRow &&
               old.m_endRow == candidate.m_endRow) {
      merged.push_back(old);
      ++i;
      ++j;
    } else {
      merged.push_back(candidate);
      ++j;
      while (i < existing.size() &&
             existing[i].m_startRow < candidate.m_endRow &&
             candidate.m_startRow < existing[i].m_endRow)
        ++i;
    }
  }
  merged.insert(merged.end(), existing.begin() + i, existing.end());
  merged.insert(merged.end(), candidates.begin() + j, candidates.end());
  return merged;
}

//! Calls \b change on each tween reaching into the selected rows, then applies
//! the changed columns as one undoable step.
template <class Change>
void changeSelectedTweens(const QString &historyString, Change change) {
  int r0, c0, r1, c1;
  getTargetCells(r0, c0, r1, c1);
  bool found = false;
  TUndoManager::manager()->beginBlock();
  for (int c = c0; c <= c1; ++c) {
    TXshLevelColumn *column = levelColumn(c);
    if (!column || column->isLocked()) continue;
    std::vector<TShapeTween> tweens;
    for (TShapeTween tween : column->getShapeTweens()) {
      bool selected = tween.m_startRow <= r1 && tween.m_endRow > r0;
      found         = found || selected;
      if (!selected || change(tween, r0, r1)) tweens.push_back(tween);
    }
    ShapeTweenCmd::setShapeTweens(column, tweens, historyString);
  }
  TUndoManager::manager()->endBlock();
  if (!found)
    DVGui::info(QObject::tr("There is no shape tween in the selected cells."));
}

//=============================================================================
//    Settings
//=============================================================================

class ShapeTweenSettingsDialog final : public DVGui::Dialog {
  QComboBox *m_easing;
  QCheckBox *m_retainConnections;

public:
  static const int RemoveCode = 2;

  ShapeTweenSettingsDialog(const TShapeTween &tween)
      : Dialog(TApp::instance()->getMainWindow(), true) {
    setWindowTitle(QObject::tr("Shape Tween Settings"));

    m_easing = new QComboBox;
    m_easing->addItems(QStringList()
                       << QObject::tr("Linear") << QObject::tr("Ease in")
                       << QObject::tr("Ease out")
                       << QObject::tr("Ease in and out"));
    m_easing->setCurrentIndex(int(tween.m_easing));

    // The dialog gives each label the height its widget has now
    m_easing->setFixedHeight(22);
    addWidget(QObject::tr("Easing:"), m_easing);

    m_retainConnections =
        new QCheckBox(QObject::tr("Retain stroke connections"));
    m_retainConnections->setChecked(tween.m_retainConnections);
    addWidget(m_retainConnections);

    QPushButton *ok     = new QPushButton(QObject::tr("OK"));
    QPushButton *remove = new QPushButton(QObject::tr("Remove Shape Tween"));
    QPushButton *cancel = new QPushButton(QObject::tr("Cancel"));
    ok->setDefault(true);
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(remove, &QPushButton::clicked, this,
            [this]() { done(RemoveCode); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    addButtonBarWidget(ok, remove, cancel);
  }

  void apply(TShapeTween &tween) const {
    tween.m_easing = TInbetween::TweenAlgorithm(m_easing->currentIndex());
    tween.m_retainConnections = m_retainConnections->isChecked();
  }
};

//=============================================================================
//    Paste as Drawings
//=============================================================================

//! The new drawings made by baking in-betweens.
class BakedDrawingsUndo final : public TUndo {
public:
  struct Drawing {
    TXshSimpleLevelP level;
    TFrameId fid;
    TImageP image;
  };

private:
  std::vector<Drawing> m_drawings;

  static void notify() {
    TApp::instance()->getCurrentLevel()->notifyLevelChange();
    notifyTweensChanged();
  }

public:
  void add(const Drawing &d) { m_drawings.push_back(d); }
  bool isEmpty() const { return m_drawings.empty(); }

  void undo() const override {
    for (const Drawing &d : m_drawings) {
      d.level->eraseFrame(d.fid);
      d.level->setDirtyFlag(true);
      IconGenerator::instance()->remove(d.level.getPointer(), d.fid);
    }
    notify();
  }

  void redo() const override {
    for (const Drawing &d : m_drawings) {
      d.level->setFrame(d.fid, TImageP(d.image->cloneImage()));
      d.level->setDirtyFlag(true);
      IconGenerator::instance()->invalidate(d.level.getPointer(), d.fid);
    }
    notify();
  }

  int getSize() const override {
    size_t size = sizeof(*this) + m_drawings.capacity() * sizeof(Drawing);
    for (const Drawing &d : m_drawings)
      size += ShapeTweens::imageMemorySize(d.image);
    return int(std::min(size, size_t((std::numeric_limits<int>::max)())));
  }
  QString getHistoryString() override {
    return QObject::tr("Bake Shape Tween Drawings");
  }
  int getHistoryType() override { return HistoryType::Xsheet; }
};

//-----------------------------------------------------------------------------

class ShapeTweenCellsUndo final : public TUndo {
  TXshColumnP m_column;
  int m_row;
  std::vector<TXshCell> m_before, m_after;

  void set(std::vector<TXshCell> cells) const {
    m_column->getCellColumn()->setCells(m_row, (int)cells.size(), cells.data());
    notifyTweensChanged();
  }

public:
  ShapeTweenCellsUndo(TXshColumn *column, int row,
                      const std::vector<TXshCell> &before,
                      const std::vector<TXshCell> &after)
      : m_column(column), m_row(row), m_before(before), m_after(after) {}

  void undo() const override { set(m_before); }
  void redo() const override { set(m_after); }

  int getSize() const override {
    return sizeof(*this) + int(2 * m_before.size() * sizeof(TXshCell));
  }
  QString getHistoryString() override {
    return QObject::tr("Convert inbetween to drawing");
  }
  int getHistoryType() override { return HistoryType::Xsheet; }
};

//-----------------------------------------------------------------------------

//! Drawings renumbered to make room for a new one.
class RenumberUndo final : public TUndo {
  TXshSimpleLevelP m_level;
  std::vector<TFrameId> m_oldFids, m_newFids;

  void renumber(const std::vector<TFrameId> &from,
                const std::vector<TFrameId> &to) const {
    TApp *app    = TApp::instance();
    TXsheet *xsh = app->getCurrentScene()->getScene()->getTopXsheet();
    std::vector<TXshChildLevel *> childLevels;
    ToolUtils::doUpdateXSheet(m_level.getPointer(), from, to, xsh, childLevels);
    m_level->renumber(to);
    m_level->setDirtyFlag(true);
    app->getCurrentLevel()->notifyLevelChange();
    notifyTweensChanged();
  }

public:
  RenumberUndo(TXshSimpleLevel *level, const std::vector<TFrameId> &oldFids,
               const std::vector<TFrameId> &newFids)
      : m_level(level), m_oldFids(oldFids), m_newFids(newFids) {}

  void undo() const override { renumber(m_newFids, m_oldFids); }
  void redo() const override { renumber(m_oldFids, m_newFids); }

  int getSize() const override {
    return sizeof(*this) +
           int((m_oldFids.size() + m_newFids.size()) * sizeof(TFrameId));
  }
  QString getHistoryString() override {
    return QObject::tr("Renumber Drawings");
  }
  int getHistoryType() override { return HistoryType::Xsheet; }
};

//-----------------------------------------------------------------------------

//! The number of a new drawing for the cell at \b row, chosen as when a tool
//! creates one in a hold cell: with Auto Renumber, it follows the drawings
//! above it in the column and the drawings after it are renumbered to make
//! room, with an undo added for that.
TFrameId newDrawingFId(TXshSimpleLevel *level, TXshCellColumn *column,
                       int row) {
  const Preferences *pref = Preferences::instance();
  ToonzScene *scene       = TApp::instance()->getCurrentScene()->getScene();
  bool animationSheet     = pref->isAnimationSheetEnabled();
  TFrameId fid;
  if (pref->isAutorenumberEnabled()) {
    TFrameId maxFid;
    if (animationSheet) {
      fid    = TFrameId(row + 1);
      maxFid = TFrameId(row);
    } else {
      int r0, r1;
      column->getRange(r0, r1);
      fid = ToolUtils::getDesiredFId(column, r0, level, row, maxFid);
    }
    std::vector<TFrameId> oldFids, newFids;
    level->getFids(oldFids);
    if (ToolUtils::renumberForInsertFId(level, fid, maxFid,
                                        scene->getTopXsheet())) {
      level->getFids(newFids);
      level->setDirtyFlag(true);
      TUndoManager::manager()->add(new RenumberUndo(level, oldFids, newFids));
    }
  } else
    fid = animationSheet ? ToolUtils::getNewFrameId(level, row)
                         : level->index2fid(level->getFrameCount());
  level->formatFId(fid, scene->getProperties()->formatTemplateFIdForInput());
  return fid;
}

//-----------------------------------------------------------------------------

void pasteAsDrawings() {
  TApp *app                 = TApp::instance();
  TCellSelection *selection = dynamic_cast<TCellSelection *>(
      app->getCurrentSelection()->getSelection());
  QClipboard *clipboard = QApplication::clipboard();
  const TCellKeyframeData *cellKeyframeData =
      dynamic_cast<const TCellKeyframeData *>(clipboard->mimeData());
  const TCellData *data =
      dynamic_cast<const TCellData *>(clipboard->mimeData());
  if (!data && cellKeyframeData) data = cellKeyframeData->getCellData();
  if (!selection || selection->isEmpty()) return;
  if (!data || !data->hasTweens()) {
    DVGui::info(
        QObject::tr("Copy cells of a shape tween to paste them as drawings."));
    return;
  }

  std::unique_ptr<BakedDrawingsUndo> undo(new BakedDrawingsUndo);
  std::vector<TXshCell> cells;
  std::map<TXshSimpleLevel *, int> lastNumber;
  for (int c = 0; c < data->getColCount(); ++c) {
    // A hold repeats the drawing baked for its pose
    std::map<std::pair<int, int>, TXshCell> baked;
    const std::vector<TCellData::CopiedTween> &tweens = data->getTweens(c);
    for (int r = 0; r < data->getRowCount(); ++r) {
      TXshCell cell = data->getCell(r, c);
      for (int i = 0; i < (int)tweens.size(); ++i) {
        const TCellData::CopiedTween &copied = tweens[i];
        if (!copied.valid || !copied.tween.contains(r)) continue;
        int poseRow = copied.tween.getPoseRow(r);
        auto key    = std::make_pair(i, poseRow);
        auto found  = baked.find(key);
        if (found != baked.end()) {
          cell = found->second;
          break;
        }
        TImageP image =
            ShapeTweens::generate(copied.a, copied.b, copied.tween, r);
        TXshSimpleLevel *level = copied.a.getSimpleLevel();
        if (!image || !level || level->isReadOnly()) break;

        auto number = lastNumber.find(level);
        if (number == lastNumber.end())
          number = lastNumber
                       .insert(std::make_pair(level,
                                              level->getLastFid().getNumber()))
                       .first;
        TFrameId fid(++number->second);
        undo->add({level, fid, TImageP(image->cloneImage())});
        cell       = TXshCell(level, fid);
        baked[key] = cell;
        break;
      }
      cells.push_back(cell);
    }
  }

  // The cells were gathered column by column, as TCellData stores them
  std::unique_ptr<TCellData> bakedData(data->clone());
  bakedData->replaceCells(cells);
  bakedData->clearTweens();

  std::unique_ptr<TUndo> additionalUndo;
  if (!undo->isEmpty()) additionalUndo.reset(undo.release());
  selection->pasteCellData(bakedData.get(), additionalUndo);
}

}  // namespace

//=============================================================================

void ShapeTweenCmd::setShapeTweens(TXshLevelColumn *column,
                                   const std::vector<TShapeTween> &tweens,
                                   const QString &historyString) {
  std::vector<TShapeTween> before = column->getShapeTweens();
  if (before == tweens) return;
  column->setShapeTweens(tweens);
  TUndoManager::manager()->add(new ShapeTweensUndo(
      column, before, column->getShapeTweens(), historyString));
  notifyTweensChanged();
}

//-----------------------------------------------------------------------------

int ShapeTweenCmd::convertToDrawings(int r0, int c0, int r1, int c1) {
  TXsheet *xsh  = TApp::instance()->getCurrentXsheet()->getXsheet();
  int converted = 0;

  TUndoManager::manager()->beginBlock();
  for (int col = std::max(c0, 0); col <= c1; ++col) {
    TXshLevelColumn *column = levelColumn(col);
    if (!column || column->isLocked()) continue;

    // What each tween cell shows, worked out before anything changes. A hold
    // shares the drawing made for its pose.
    struct Conversion {
      int row, end;              // the row, and the end of its tween
      std::pair<int, int> pose;  // its tween's start and its pose row
    };
    struct Pose {
      TXshSimpleLevel *level;
      TImageP image;
    };
    std::vector<Conversion> conversions;
    std::map<std::pair<int, int>, Pose> poses;
    bool readOnly = false;
    for (int row = r0; row <= r1; ++row) {
      if (!ShapeTweens::isTweenCell(xsh, row, col)) continue;
      const TShapeTween &tween = *column->getShapeTween(row);
      const TXshCell a         = column->getCell(tween.m_startRow);
      TXshSimpleLevel *level   = a.getSimpleLevel();
      if (level->isReadOnly()) {
        readOnly = true;
        break;
      }
      auto pose = std::make_pair(tween.m_startRow, tween.getPoseRow(row));
      if (!poses.count(pose)) {
        TImageP shown = ShapeTweens::generate(
            a, column->getCell(tween.m_endRow), tween, row);
        // A hold of key A shows it; else no in-between could be made
        if (!shown && pose.second == tween.m_startRow)
          shown = a.getImage(false);
        if (!shown) continue;
        poses[pose] = {level, TImageP(shown->cloneImage())};
      }
      conversions.push_back({row, tween.m_endRow, pose});
    }
    if (readOnly) {
      DVGui::warning(QObject::tr("The level is not editable."));
      continue;
    }
    if (conversions.empty()) continue;

    // Each converted cell is a key now: it and the cells after it in its tween
    // hold its new drawing. The drawings are made from the top, each numbered
    // after the drawings above it in the column.
    std::map<std::pair<int, int>, TXshCell> made;
    for (const Conversion &conversion : conversions) {
      auto found = made.find(conversion.pose);
      if (found == made.end()) {
        const Pose &pose = poses[conversion.pose];
        TFrameId fid     = newDrawingFId(pose.level, column, conversion.row);
        BakedDrawingsUndo *drawing = new BakedDrawingsUndo;
        drawing->add({pose.level, fid, pose.image});
        drawing->redo();
        TUndoManager::manager()->add(drawing);
        found = made.insert({conversion.pose, TXshCell(pose.level, fid)}).first;
      }
      int count = conversion.end - conversion.row;
      std::vector<TXshCell> before(count), after(count, found->second);
      column->getCells(conversion.row, count, before.data());
      ShapeTweenCellsUndo *cells =
          new ShapeTweenCellsUndo(column, conversion.row, before, after);
      cells->redo();
      TUndoManager::manager()->add(cells);
    }

    // Split the tweens at the converted cells
    std::vector<TShapeTween> tweens = column->getShapeTweens();
    for (const Conversion &conversion : conversions) {
      int row = conversion.row;
      for (size_t i = 0; i < tweens.size(); ++i) {
        if (!tweens[i].contains(row) || row == tweens[i].m_startRow) continue;
        std::vector<TShapeTween> halves = ShapeTweens::split(tweens[i], row);
        tweens.erase(tweens.begin() + i);
        tweens.insert(tweens.begin() + i, halves.begin(), halves.end());
        break;
      }
    }
    // Drop the parts of split tweens left holding one drawing, as between a
    // pose and its hold
    auto isConverted = [&](int row) {
      return std::any_of(conversions.begin(), conversions.end(),
                         [row](const Conversion &c) { return c.row == row; });
    };
    tweens.erase(std::remove_if(tweens.begin(), tweens.end(),
                                [&](const TShapeTween &tween) {
                                  return (isConverted(tween.m_startRow) ||
                                          isConverted(tween.m_endRow)) &&
                                         column->getCell(tween.m_startRow) ==
                                             column->getCell(tween.m_endRow);
                                }),
                 tweens.end());

    setShapeTweens(column, tweens, QObject::tr("Convert inbetween to drawing"));
    converted += (int)conversions.size();
  }
  TUndoManager::manager()->endBlock();
  return converted;
}

//-----------------------------------------------------------------------------

void ShapeTweenCmd::askToConvert() {
  TApp *app = TApp::instance();
  int row   = app->getCurrentFrame()->getFrame();
  int col   = app->getCurrentColumn()->getColumnIndex();
  if (!ShapeTweens::isTweenCell(app->getCurrentXsheet()->getXsheet(), row, col))
    return;
  int answer = DVGui::MsgBox(
      QObject::tr("Convert this frame to a drawing? The tween will be split "
                  "here."),
      QObject::tr("Convert"), QObject::tr("Cancel"), 0);
  if (answer == 1) convertToDrawings(row, col, row, col);
}

//-----------------------------------------------------------------------------

bool ShapeTweenCmd::canCreate() {
  int r0, c0, r1, c1;
  getTargetCells(r0, c0, r1, c1);
  for (int c = c0; c <= c1; ++c) {
    TXshLevelColumn *column = levelColumn(c);
    if (!column || column->isLocked()) continue;
    int row = r0;
    TShapeTween candidate;
    while (nextShapeTweenCandidate(column, r1, row, candidate)) {
      const TShapeTween *existing = column->getShapeTween(candidate.m_startRow);
      if (!existing || existing->m_startRow != candidate.m_startRow ||
          existing->m_endRow != candidate.m_endRow)
        return true;
    }
  }
  return false;
}

//-----------------------------------------------------------------------------

bool ShapeTweenCmd::reframe(int r0, int c0, int r1, int c1, int step) {
  // The tween of each column, or nothing if a column isn't inside one
  std::vector<std::pair<TXshLevelColumn *, int>> targets;
  for (int c = c0; c <= c1; ++c) {
    TXshLevelColumn *column = levelColumn(c);
    if (!column) return false;
    const std::vector<TShapeTween> &tweens = column->getShapeTweens();
    auto it = std::find_if(tweens.begin(), tweens.end(),
                           [r0, r1](const TShapeTween &tween) {
                             return tween.contains(r0) && r1 <= tween.m_endRow;
                           });
    if (it == tweens.end()) return false;
    targets.push_back({column, int(it - tweens.begin())});
  }

  TUndoManager::manager()->beginBlock();
  for (const auto &target : targets) {
    TXshLevelColumn *column = target.first;
    if (column->isLocked()) continue;
    std::vector<TShapeTween> tweens = column->getShapeTweens();
    tweens[target.second].setPoseStep(step);
    setShapeTweens(column, tweens, QObject::tr("Shape Tween Timing"));
  }
  TUndoManager::manager()->endBlock();
  return true;
}

//-----------------------------------------------------------------------------

bool ShapeTweenCmd::refuseReframe(int r0, int r1,
                                  const std::vector<int> &columns) {
  for (int c : columns) {
    TXshLevelColumn *column = levelColumn(c);
    if (!column) continue;
    // Reframe also takes the cells holding the last row's drawing
    int last = r1;
    while (column->getCell(last + 1) == column->getCell(r1) &&
           !column->isCellEmpty(last + 1))
      ++last;
    for (const TShapeTween &tween : column->getShapeTweens())
      if (tween.m_startRow <= last && tween.m_endRow > r0) {
        DVGui::warning(QObject::tr(
            "Reframe would collapse the shape tween in the selection. To "
            "change a tween's timing, select only its cells and use Reframe "
            "on 1's to 4's."));
        return true;
      }
  }
  return false;
}

//=============================================================================
//    Commands
//=============================================================================

class ConvertInbetweenToDrawingCommand final : public MenuItemHandler {
public:
  ConvertInbetweenToDrawingCommand()
      : MenuItemHandler(MI_ConvertInbetweenToDrawing) {}

  void execute() override {
    int r0, c0, r1, c1;
    getTargetCells(r0, c0, r1, c1);
    if (!ShapeTweenCmd::convertToDrawings(r0, c0, r1, c1))
      DVGui::info(QObject::tr(
          "Select poses or holds of a shape tween to convert them."));
  }
} convertShapeTweenFrameCommand;

class CreateShapeTweenCommand final : public MenuItemHandler {
public:
  CreateShapeTweenCommand() : MenuItemHandler(MI_CreateShapeTween) {}

  void execute() override {
    int r0, c0, r1, c1;
    getTargetCells(r0, c0, r1, c1);
    bool created = false;
    const bool retainConnections =
        Preferences::instance()->getInbetweenRetainConnections();
    TUndoManager::manager()->beginBlock();
    for (int c = c0; c <= c1; ++c) {
      TXshLevelColumn *column = levelColumn(c);
      if (!column || column->isLocked()) continue;
      std::vector<TShapeTween> candidates;
      int row = r0;
      TShapeTween candidate;
      while (nextShapeTweenCandidate(column, r1, row, candidate)) {
        candidate.m_retainConnections = retainConnections;
        candidates.push_back(candidate);
      }
      if (candidates.empty()) continue;
      created = true;

      std::vector<TShapeTween> after =
          mergeShapeTweenCandidates(column->getShapeTweens(), candidates);
      ShapeTweenCmd::setShapeTweens(column, after,
                                    QObject::tr("Create Shape Tween"));
    }
    TUndoManager::manager()->endBlock();
    if (!created)
      DVGui::warning(QObject::tr(
          "A shape tween needs cells holding a Toonz Vector drawing, followed "
          "by another drawing of the same level."));
  }
} createShapeTweenCommand;

//-----------------------------------------------------------------------------

class RemoveShapeTweenCommand final : public MenuItemHandler {
public:
  RemoveShapeTweenCommand() : MenuItemHandler(MI_RemoveShapeTween) {}

  void execute() override {
    changeSelectedTweens(QObject::tr("Remove Shape Tween"),
                         [](TShapeTween &, int, int) { return false; });
  }
} removeShapeTweenCommand;

//-----------------------------------------------------------------------------

class SetTweenFrameCommand final : public MenuItemHandler {
  bool m_hold;

public:
  SetTweenFrameCommand(const char *id, bool hold)
      : MenuItemHandler(id), m_hold(hold) {}

  void execute() override {
    bool hold = m_hold;
    changeSelectedTweens(hold ? QObject::tr("Set as hold frame")
                              : QObject::tr("Set as inbetween frame"),
                         [hold](TShapeTween &tween, int r0, int r1) {
                           tween.setHolds(r0, r1, hold);
                           return true;
                         });
  }
} setInbetweenFrameCommand(MI_SetInbetweenFrame, false),
    setHoldFrameCommand(MI_SetHoldFrame, true);

//-----------------------------------------------------------------------------

class ShapeTweenSettingsCommand final : public MenuItemHandler {
public:
  ShapeTweenSettingsCommand() : MenuItemHandler(MI_ShapeTweenSettings) {}

  void execute() override {
    int r0, c0, r1, c1;
    getTargetCells(r0, c0, r1, c1);
    // The dialog shows the first selected tween and applies to all of them
    TXshLevelColumn *column  = nullptr;
    const TShapeTween *first = nullptr;
    for (int c = c0; c <= c1 && !first; ++c)
      if ((column = levelColumn(c)))
        for (const TShapeTween &tween : column->getShapeTweens())
          if (tween.m_startRow <= r1 && tween.m_endRow > r0) {
            first = &tween;
            break;
          }
    if (!first) {
      DVGui::info(
          QObject::tr("There is no shape tween in the selected cells."));
      return;
    }
    ShapeTweenSettingsDialog dialog(*first);
    int result = dialog.exec();
    if (result == ShapeTweenSettingsDialog::RemoveCode)
      CommandManager::instance()->execute(MI_RemoveShapeTween);
    else if (result == QDialog::Accepted)
      changeSelectedTweens(QObject::tr("Shape Tween Settings"),
                           [&dialog](TShapeTween &tween, int, int) {
                             dialog.apply(tween);
                             return true;
                           });
  }
} shapeTweenSettingsCommand;

//-----------------------------------------------------------------------------

class PasteAsDrawingsCommand final : public MenuItemHandler {
public:
  PasteAsDrawingsCommand() : MenuItemHandler(MI_PasteAsDrawings) {}

  void execute() override { pasteAsDrawings(); }
} pasteAsDrawingsCommand;
