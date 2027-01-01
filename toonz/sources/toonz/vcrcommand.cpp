

// Tnz6 includes
#include "menubarcommandids.h"
#include "tapp.h"
#include "sceneviewer.h"

// TnzQt includes
#include "toonzqt/menubarcommand.h"
#include "toonzqt/flipconsole.h"

// TnzLib includes
#include "toonz/txsheet.h"
#include "toonz/txshcell.h"
#include "toonz/txsheethandle.h"
#include "toonz/tframehandle.h"
#include "toonz/tcolumnhandle.h"
#include "toonz/preferences.h"
#include "toonz/txshsimplelevel.h"
#include "toonz/txshlevelhandle.h"
#include "toonz/txshlevelcolumn.h"
#include "toonz/tshapetween.h"

#include <QApplication>

//**********************************************************************************
//    Commands  definition
//**********************************************************************************

class LinkToggleCommand final : public MenuItemHandler {
public:
  LinkToggleCommand() : MenuItemHandler("MI_Link") {}
  void execute() override { FlipConsole::toggleLinked(); }
} linkToggleCommand;

//-----------------------------------------------------------------------------

class VcrCommand final : public MenuItemHandler {
  FlipConsole::EGadget m_buttonId;

public:
  VcrCommand(const char *cmdId, FlipConsole::EGadget buttonId)
      : MenuItemHandler(cmdId), m_buttonId(buttonId) {}
  void execute() override {
    FlipConsole *console = FlipConsole::getCurrent();
    if (console) console->pressButton(m_buttonId);
  }
};

//-----------------------------------------------------------------------------

class NextDrawingCommand final : public MenuItemHandler {
public:
  NextDrawingCommand() : MenuItemHandler(MI_NextDrawing) {}

  void execute() override {
    auto app = TApp::instance();

    if (app->getCurrentFrame()->isEditingScene()) {
      TXsheet *xsh = app->getCurrentXsheet()->getXsheet();

      int row = app->getCurrentFrame()->getFrame();
      int col = app->getCurrentColumn()->getColumnIndex();

      const TXshCell &cell = xsh->getCell(row, col);
      int frameCount       = xsh->getFrameCount();
      while (row < frameCount) {
        row++;
        if (xsh->getCell(row, col).isEmpty()) continue;
        if (xsh->getCell(row, col) != cell) {
          TApp::instance()->getCurrentFrame()->setFrame(row);
          break;
        }
      }
    } else {
      TXshSimpleLevel *sl = app->getCurrentLevel()->getSimpleLevel();
      if (!sl) return;

      TFrameId currentFid = app->getCurrentFrame()->getFid();
      int currentIndex    = sl->fid2index(currentFid);
      int frameCount      = sl->getFrameCount();
      int i               = currentIndex + 1;
      if (i < frameCount) {
        TFrameId fid = sl->getFrameId(i);
        if (fid != TFrameId()) app->getCurrentFrame()->setFid(fid);
      }
    }
  }
};

//-----------------------------------------------------------------------------

class PrevDrawingCommand final : public MenuItemHandler {
public:
  PrevDrawingCommand() : MenuItemHandler(MI_PrevDrawing) {}

  void execute() override {
    auto app = TApp::instance();

    if (app->getCurrentFrame()->isEditingScene()) {
      TXsheet *xsh = TApp::instance()->getCurrentXsheet()->getXsheet();

      int row = TApp::instance()->getCurrentFrame()->getFrame();
      int col = TApp::instance()->getCurrentColumn()->getColumnIndex();

      TXshCell cell = xsh->getCell(row, col);

      // A shape tween cell showing an inbetween isn't showing its drawing:
      // that drawing, the tween's key A, is the previous one.
      if (ShapeTweens::isTweenCell(xsh, row, col)) {
        const TShapeTween *tween =
            xsh->getColumn(col)->getLevelColumn()->getShapeTween(row);
        if (tween->getPoseRow(row) != tween->m_startRow) {
          TApp::instance()->getCurrentFrame()->setFrame(tween->m_startRow);
          return;
        }
      }

      // Get *last* cell in previous uniform cell block
      while (row >= 0) {
        row--;
        if (xsh->getCell(row, col).isEmpty()) continue;
        if (xsh->getCell(row, col) != cell) {
          cell = xsh->getCell(row, col);
          break;
        }
      }

      if (row >= 0) {
        cell = xsh->getCell(row, col);
        // Get *first* cell in current uniform cell block
        while (row > 0 && xsh->getCell(row - 1, col) == cell) --row;
        TApp::instance()->getCurrentFrame()->setFrame(row);
      }
    } else {
      TXshSimpleLevel *sl = app->getCurrentLevel()->getSimpleLevel();
      if (!sl) return;

      TFrameId currentFid = app->getCurrentFrame()->getFid();
      int currentIndex    = sl->fid2index(currentFid);
      int i               = currentIndex - 1;
      if (i >= 0) {
        TFrameId fid = sl->getFrameId(i);
        if (fid != TFrameId()) app->getCurrentFrame()->setFid(fid);
      }
    }
  }
};

//-----------------------------------------------------------------------------

class NextFramePastEndCommand final : public MenuItemHandler {
public:
  NextFramePastEndCommand() : MenuItemHandler(MI_NextFramePastEnd) {}

  void execute() override {
    TFrameHandle *fh = TApp::instance()->getCurrentFrame();
    if (!fh->isEditingScene()) {
      FlipConsole *console = FlipConsole::getCurrent();
      if (console) console->pressButton(FlipConsole::eNext);
      return;
    }

    int next = fh->getFrame() + 1;
    if (next > fh->getMaxFrameIndex()) fh->setSceneFrameSize(next + 1);
    fh->setFrame(next);

    // Keep the viewer on the new empty frame.
    FlipConsole *console = FlipConsole::getCurrent();
    if (!console) return;
    int from, to, step;
    console->getFrameRange(from, to, step);
    int current = next + 1;
    if (current > to) console->setFrameRange(from, current, step, current);
  }
};

//-----------------------------------------------------------------------------

class PrevFramePastEndCommand final : public MenuItemHandler {
public:
  PrevFramePastEndCommand() : MenuItemHandler(MI_PrevFramePastEnd) {}

  void execute() override {
    TFrameHandle *fh = TApp::instance()->getCurrentFrame();
    if (!fh->isEditingScene()) {
      FlipConsole *console = FlipConsole::getCurrent();
      if (console) console->pressButton(FlipConsole::ePrev);
      return;
    }

    fh->setFrame(std::max(fh->getFrame() - 1, 0));
  }
};

//-----------------------------------------------------------------------------

class NextStepCommand final : public MenuItemHandler {
public:
  NextStepCommand() : MenuItemHandler(MI_NextStep) {}

  void execute() override {
    int row  = TApp::instance()->getCurrentFrame()->getFrame();
    int step = Preferences::instance()->getXsheetStep();

    TApp::instance()->getCurrentFrame()->setFrame(row + step);
  }
};

//-----------------------------------------------------------------------------

class PrevStepCommand final : public MenuItemHandler {
public:
  PrevStepCommand() : MenuItemHandler(MI_PrevStep) {}

  void execute() override {
    int row  = TApp::instance()->getCurrentFrame()->getFrame();
    int step = Preferences::instance()->getXsheetStep();

    TApp::instance()->getCurrentFrame()->setFrame(std::max(row - step, 0));
  }
};

//-----------------------------------------------------------------------------

class ShortPlayCommand final : public MenuItemHandler {
public:
  ShortPlayCommand() : MenuItemHandler(MI_ShortPlay) {}

  void execute() override {
    int currentFrame        = TApp::instance()->getCurrentFrame()->getFrame();
    int shortPlayFrameCount = Preferences::instance()->getShortPlayFrameCount();
    int frameCount =
        TApp::instance()->getCurrentXsheet()->getXsheet()->getFrameCount();
    int stopFrame  = std::min(currentFrame, frameCount);
    int startFrame = std::max(0, stopFrame - shortPlayFrameCount);
    FlipConsole::getCurrent()->setStopAt(stopFrame + 1);

    TApp::instance()->getCurrentFrame()->setFrame(startFrame);
    CommandManager::instance()->execute(MI_Play);
  }
};

//-----------------------------------------------------------------------------

class NextKeyframeCommand final : public MenuItemHandler {
public:
  NextKeyframeCommand() : MenuItemHandler(MI_NextKeyframe) {}

  void execute() override {
    QString navControlList[6] = {"LevelPalette",   "StudioPalette",
                                 "FunctionEditor", "FxSettings",
                                 "ComboViewer",    "SceneViewer"};

    QWidget *panel = QApplication::focusWidget();
    if (!panel) panel = TApp::instance()->getActiveViewer();
    while (panel) {
      QString pane = panel->objectName();
      if (panel->windowType() == Qt::WindowType::SubWindow ||
          panel->windowType() == Qt::WindowType::Tool) {
        if (std::find(navControlList, navControlList + 6, pane) !=
            (navControlList + 6)) {
          TApp::instance()->getCurrentFrame()->emitTriggerNextKeyframe(panel);
          break;
        } else
          panel = TApp::instance()->getActiveViewer()->parentWidget();
      } else
        panel = panel->parentWidget();
    }
  }
};

//-----------------------------------------------------------------------------

class PrevKeyframeCommand final : public MenuItemHandler {
public:
  PrevKeyframeCommand() : MenuItemHandler(MI_PrevKeyframe) {}

  void execute() override {
    QString navControlList[6] = {"LevelPalette",   "StudioPalette",
                                 "FunctionEditor", "FxSettings",
                                 "ComboViewer",    "SceneViewer"};

    QWidget *panel = QApplication::focusWidget();
    if (!panel) panel = TApp::instance()->getActiveViewer();
    while (panel) {
      QString pane = panel->objectName();
      if (panel->windowType() == Qt::WindowType::SubWindow ||
          panel->windowType() == Qt::WindowType::Tool) {
        if (std::find(navControlList, navControlList + 6, pane) !=
            (navControlList + 6)) {
          TApp::instance()->getCurrentFrame()->emitTriggerPrevKeyframe(panel);
          break;
        } else
          panel = TApp::instance()->getActiveViewer()->parentWidget();
      } else
        panel = panel->parentWidget();
    }
  }
};

//**********************************************************************************
//    Commands  instantiation
//**********************************************************************************

VcrCommand playCommand(MI_Play, FlipConsole::ePlay),
    pauseCommand(MI_Pause, FlipConsole::ePause),
    loopCommand(MI_Loop, FlipConsole::eLoop),
    firstFrameCommand(MI_FirstFrame, FlipConsole::eFirst),
    lastFrameCommand(MI_LastFrame, FlipConsole::eLast),
    nextFrameCommand(MI_NextFrame, FlipConsole::eNext),
    prevFrameCommand(MI_PrevFrame, FlipConsole::ePrev),

    redChannelCommand(MI_RedChannel, FlipConsole::eRed),
    greenChannelCommand(MI_GreenChannel, FlipConsole::eGreen),
    blueChannelCommand(MI_BlueChannel, FlipConsole::eBlue),
    matteChannelCommand(MI_MatteChannel, FlipConsole::eMatte),

    redChannelGCommand(MI_RedChannelGreyscale, FlipConsole::eGRed),
    greenChannelGComman(MI_GreenChannelGreyscale, FlipConsole::eGGreen),
    blueChannelGCommand(MI_BlueChannelGreyscale, FlipConsole::eGBlue),

    compareCommand(MI_CompareToSnapshot, FlipConsole::eCompare),
    blankFramesCommand(MI_ToggleBlankFrames, FlipConsole::eBlankFrames),
    histogramCommand(MI_Histogram, FlipConsole::eHisto);

NextDrawingCommand nextDrawingCommand;
PrevDrawingCommand prevDrawingCommand;
NextFramePastEndCommand nextFramePastEndCommand;
PrevFramePastEndCommand prevFramePastEndCommand;
NextStepCommand nextStepCommand;
PrevStepCommand prevStepCommand;
ShortPlayCommand shortPlayCommand;

NextKeyframeCommand nextKeyframeCommand;
PrevKeyframeCommand prevKeyframeCommand;
