// Tests of live shape tweens: the tweens of xsheet columns, how they follow
// cell edits, what they show in the viewer, and how they are saved.

#include "testing.h"

#include "trasterimage.h"  // needed by stagevisitor.h

#include "toonz/imagemanager.h"
#include "toonz/imagepainter.h"
#include "toonz/onionskinmask.h"
#include "toonz/stage.h"
#include "toonz/stage2.h"
#include "toonz/stageplayer.h"
#include "toonz/stagevisitor.h"
#include "toonz/toonzscene.h"
#include "toonz/tshapetween.h"
#include "toonz/txshcell.h"
#include "toonz/txsheet.h"
#include "toonz/txshlevelcolumn.h"
#include "toonz/txshleveltypes.h"
#include "toonz/txshsimplelevel.h"

#include "tpalette.h"
#include "tregion.h"
#include "tstroke.h"
#include "tvectorimage.h"

#include <QGuiApplication>

#include <algorithm>
#include <cmath>
#include <set>
#include <vector>

namespace {

const int Ink = 1;
int Red = 0, Blue = 0;

TPaletteP makePalette() {
  TPaletteP palette = new TPalette();
  Red               = palette->addStyle(TPixel32(255, 0, 0));
  Blue              = palette->addStyle(TPixel32(0, 0, 255));
  for (int id : {Red, Blue}) palette->getPage(0)->addStyle(id);
  return palette;
}

TPaletteP g_palette;

TVectorImageP newDrawing() {
  TVectorImageP img = new TVectorImage;
  img->setPalette(g_palette.getPointer());
  return img;
}

//! A closed stroke of straight sides around the rectangle.
void addRect(const TVectorImageP &img, double x, double y, double w, double h) {
  std::vector<TPointD> corners = {TPointD(x, y), TPointD(x + w, y),
                                  TPointD(x + w, y + h), TPointD(x, y + h)};
  std::vector<TThickPoint> cps(1, TThickPoint(corners[0], 1));
  for (size_t i = 1; i <= corners.size(); ++i) {
    TPointD a = corners[i - 1], b = corners[i % corners.size()];
    cps.push_back(TThickPoint((a + b) * 0.5, 1));
    cps.push_back(TThickPoint(b, 1));
  }
  TStroke *s = new TStroke(cps);
  s->setStyle(Ink);
  s->setSelfLoop(true);
  img->addStroke(s);
}

void paint(const TVectorImageP &img, double x, double y, int style) {
  img->findRegions();
  CHECK(img->fill(TPointD(x, y), style) >= 0);
}

//! The style of the innermost region of \b img containing the point.
int colorAt(const TVectorImageP &img, double x, double y) {
  TPointD p(x, y);
  int color = 0;
  std::vector<const TRegion *> regions;
  for (UINT i = 0; i < img->getRegionCount(); ++i)
    regions.push_back(img->getRegion(i));
  while (!regions.empty()) {
    const TRegion *r = regions.back();
    regions.pop_back();
    if (!r->contains(p)) continue;
    if (r->getStyle()) color = r->getStyle();
    regions.clear();
    for (UINT i = 0; i < r->getSubregionCount(); ++i)
      regions.push_back(r->getSubregion(i));
  }
  return color;
}

//! Images set on a level stay in the image manager's cache: there is no file
//! to load them from.
class NoFileBuilder final : public ImageBuilder {
  TImageP build(int, void *) override { return TImageP(); }
  bool getInfo(TImageInfo &, int, void *) override { return false; }
};

TXshSimpleLevel *makeLevel(const std::vector<TVectorImageP> &drawings) {
  TXshSimpleLevel *sl = new TXshSimpleLevel(L"drawings");
  sl->setType(PLI_XSHLEVEL);
  sl->setPalette(g_palette.getPointer());
  for (int i = 0; i < (int)drawings.size(); ++i) {
    TFrameId fid(i + 1);
    // There is no scene to resolve a path: the image only lives in memory.
    ImageManager::instance()->bind(sl->getImageId(fid), new NoFileBuilder);
    sl->setFrame(fid, TImageP(drawings[i].getPointer()));
  }
  return sl;
}

//! Filled squares 40 units wide, one per drawing, each 100 units right of the
//! previous one.
std::vector<TVectorImageP> movingSquares(int count) {
  std::vector<TVectorImageP> drawings;
  for (int k = 0; k < count; ++k) {
    TVectorImageP img = newDrawing();
    addRect(img, 100 * k, 0, 40, 40);
    paint(img, 100 * k + 20, 20, Red);
    drawings.push_back(img);
  }
  return drawings;
}

//------------------------------------------------------------------------------

void columnsEvaluateTweens() {
  std::vector<TVectorImageP> drawings = movingSquares(3);
  TXshSimpleLevel *sl                 = makeLevel(drawings);
  sl->addRef();
  TXsheet *xsh = new TXsheet;
  xsh->addRef();

  // A on rows 1-4, B on 5, another drawing on 6.
  for (int r = 1; r <= 4; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(1)));
  xsh->setCell(5, 0, TXshCell(sl, TFrameId(2)));
  xsh->setCell(6, 0, TXshCell(sl, TFrameId(3)));
  TXshLevelColumn *column = xsh->getColumn(0)->getLevelColumn();

  int r0 = 0, r1 = 0;
  CHECK(ShapeTweens::findRange(column, 3, r0, r1) && r0 == 1 && r1 == 5);
  CHECK(ShapeTweens::findRange(column, 5, r0, r1) && r0 == 5 && r1 == 6);
  CHECK(!ShapeTweens::findRange(column, 6, r0, r1));  // nothing follows
  CHECK(!ShapeTweens::findRange(column, 0, r0, r1));  // empty

  TShapeTween tween(1, 5);
  column->addShapeTween(tween);
  CHECK(ShapeTweens::isValid(column, tween));
  CHECK(column->getShapeTween(4) && !column->getShapeTween(5) &&
        !column->getShapeTween(0));

  // The key shows its drawing, the other cells their own pose.
  CHECK(!ShapeTweens::getTweenedImage(xsh, 1, 0));
  CHECK(!ShapeTweens::getTweenedImage(xsh, 5, 0));
  CHECK(ShapeTweens::getFrameAlias(column, 1).empty());
  TVectorImageP f3 = ShapeTweens::getTweenedImage(xsh, 3, 0);
  CHECK(f3 && colorAt(f3, 70, 20) == Red);
  CHECK(f3 == TVectorImageP(ShapeTweens::getTweenedImage(xsh, 3, 0)));
  CHECK(ShapeTweens::getFrameAlias(column, 2) !=
        ShapeTweens::getFrameAlias(column, 3));
  CHECK(!ShapeTweens::showSameImage(xsh, 2, 3, 0));
  CHECK(!ShapeTweens::showSameImage(xsh, 1, 2, 0));

  // A hold repeats the previous pose; the others don't move.
  tween.m_holds.insert(4);
  column->addShapeTween(tween);
  CHECK(column->getShapeTweens().size() == 1);
  CHECK(f3 == TVectorImageP(ShapeTweens::getTweenedImage(xsh, 4, 0)));
  CHECK(ShapeTweens::showSameImage(xsh, 3, 4, 0));
  CHECK(tween.getT(4) == 0.5 && tween.getT(3) == 0.5 && tween.getT(2) == 0.25);
  tween.m_holds.insert(2);
  column->addShapeTween(tween);
  CHECK(!ShapeTweens::getTweenedImage(xsh, 2, 0));  // holds key A
  CHECK(ShapeTweens::showSameImage(xsh, 1, 2, 0));

  // Easing.
  tween.m_easing = TInbetween::EaseOutInterpolation;
  CHECK(tween.getT(3) == 0.25);

  // Editing key B changes the in-betweens.
  tween = TShapeTween(1, 5);
  column->addShapeTween(tween);
  std::string before = ShapeTweens::getFrameAlias(column, 3);
  drawings[1]->transform(TTranslation(0, 100));
  CHECK(ShapeTweens::getFrameAlias(column, 3) != before);
  f3 = ShapeTweens::getTweenedImage(xsh, 3, 0);
  CHECK(f3 && colorAt(f3, 70, 70) == Red);
  // So does repainting it.
  before = ShapeTweens::getFrameAlias(column, 3);
  CHECK(drawings[1]->fill(TPointD(120, 120), Blue) >= 0);
  CHECK(ShapeTweens::getFrameAlias(column, 3) != before);

  // A clone keeps the tweens.
  TXshColumnP clone = column->clone();
  CHECK(clone->getLevelColumn()->getShapeTweens() == column->getShapeTweens());

  // A broken range shows drawing A, until the cell is restored.
  xsh->setCell(3, 0, TXshCell(sl, TFrameId(3)));
  CHECK(!ShapeTweens::isValid(column, tween));
  CHECK(!ShapeTweens::getTweenedImage(xsh, 2, 0));
  xsh->setCell(3, 0, TXshCell(sl, TFrameId(1)));
  CHECK(ShapeTweens::getTweenedImage(xsh, 2, 0));
  xsh->setCell(5, 0, TXshCell(sl, TFrameId(1)));  // B is A
  CHECK(!ShapeTweens::getTweenedImage(xsh, 2, 0));
  xsh->clearCells(5, 0, 2);  // no B
  CHECK(!ShapeTweens::getTweenedImage(xsh, 2, 0));

  // Adding a tween replaces those it overlaps; touching ones stay.
  column->addShapeTween(TShapeTween(5, 7));
  CHECK(column->getShapeTweens().size() == 2);
  column->addShapeTween(TShapeTween(4, 6));
  CHECK(column->getShapeTweens().size() == 1);

  xsh->release();
  sl->release();
}

void inBetweensMatchTheInbetweenCommand() {
  std::vector<TVectorImageP> drawings = movingSquares(2);
  addRect(drawings[1], 300, 0, 10, 10);  // extra strokes are left out
  TXshSimpleLevel *sl = makeLevel(drawings);
  sl->addRef();
  TXsheet *xsh = new TXsheet;
  xsh->addRef();
  for (int r = 0; r < 4; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(1)));
  xsh->setCell(4, 0, TXshCell(sl, TFrameId(2)));
  xsh->getColumn(0)->getLevelColumn()->addShapeTween(TShapeTween(0, 4));

  TVectorImageP frame = ShapeTweens::getTweenedImage(xsh, 2, 0);
  CHECK(frame && frame->getStrokeCount() == 1);
  CHECK(frame && colorAt(frame, 70, 20) == Red);
  TVectorImageP baked = TInbetween(drawings[0], drawings[1]).tween(0.5);
  CHECK(frame && frame->getStrokeCount() == baked->getStrokeCount() &&
        frame->getStroke(0)->getBBox() == baked->getStroke(0)->getBBox());
  // The keys are untouched.
  CHECK(drawings[0]->getStrokeCount() == 1 &&
        drawings[1]->getStrokeCount() == 2);

  xsh->release();
  sl->release();
}

//! A triangle of three straight strokes meeting at their ends, with a fourth
//! stroke from the middle of the first side to the opposite corner.
TVectorImageP strokeTriangle(TPointD a, TPointD b, TPointD c) {
  TVectorImageP img = newDrawing();
  auto line         = [&](TPointD p, TPointD q) {
    std::vector<TThickPoint> cps = {
        TThickPoint(p, 1), TThickPoint((p + q) * 0.5, 1), TThickPoint(q, 1)};
    TStroke *s = new TStroke(cps);
    s->setStyle(Ink);
    img->addStroke(s);
  };
  line(a, b);
  line(b, c);
  line(c, a);
  line((a + b) * 0.5, c);
  return img;
}

void inBetweensCanRetainConnections() {
  TVectorImageP first =
      strokeTriangle(TPointD(0, 100), TPointD(100, 120), TPointD(90, -150));
  TVectorImageP last =
      strokeTriangle(TPointD(-250, 10), TPointD(-140, 10), TPointD(-300, -220));
  auto end = [](const TVectorImageP &img, int s, double w) {
    return img->getStroke(s)->getPoint(w);
  };
  // The largest gap at a corner, and of the fourth stroke from the first side.
  auto gaps = [&](const TVectorImageP &img, double &tGap) {
    double gap = std::max({tdistance(end(img, 0, 1), end(img, 1, 0)),
                           tdistance(end(img, 1, 1), end(img, 2, 0)),
                           tdistance(end(img, 2, 1), end(img, 0, 0)),
                           tdistance(end(img, 3, 1), end(img, 1, 1))});
    double w, dist2;
    img->getStroke(0)->getNearestW(end(img, 3, 0), w, dist2);
    tGap = std::sqrt(dist2);
    return gap;
  };

  double tGap;
  CHECK(gaps(TInbetween(first, last).tween(0.5), tGap) > 5);

  TInbetween inbetween(first, last);
  inbetween.setRetainConnections(true);
  for (double t : {0.0, 0.25, 0.5, 0.75, 1.0}) {
    TVectorImageP frame = inbetween.tween(t);
    CHECK(gaps(frame, tGap) < 0.01);
    CHECK(tGap < 0.01);
  }
}

//! A stroke from \b top to \b foot, and a base line from \b p to \b q.
TVectorImageP stemOnBase(TPointD top, TPointD foot, TPointD p, TPointD q) {
  TVectorImageP img = newDrawing();
  for (std::pair<TPointD, TPointD> l :
       {std::make_pair(top, foot), std::make_pair(p, q)}) {
    std::vector<TThickPoint> cps = {TThickPoint(l.first, 1),
                                    TThickPoint((l.first + l.second) * 0.5, 1),
                                    TThickPoint(l.second, 1)};
    TStroke *s                   = new TStroke(cps);
    s->setStyle(Ink);
    img->addStroke(s);
  }
  return img;
}

void retainedEndsSlideFromTheMiddleToTheEnd() {
  // The stem's foot rests midway on the base in A, at the base's start in B.
  TVectorImageP first = stemOnBase(TPointD(0, 100), TPointD(0, 0),
                                   TPointD(-50, 0), TPointD(50, 0));
  TVectorImageP last  = stemOnBase(TPointD(-20, 120), TPointD(-40, -10),
                                   TPointD(-40, -10), TPointD(60, 70));
  auto gap            = [](const TVectorImageP &img) {
    double w, dist2;
    img->getStroke(1)->getNearestW(img->getStroke(0)->getPoint(1), w, dist2);
    return std::sqrt(dist2);
  };
  CHECK(gap(TInbetween(first, last).tween(0.5)) > 2);

  TInbetween inbetween(first, last);
  inbetween.setRetainConnections(true);
  for (double t : {0.0, 0.25, 0.5, 0.75, 1.0}) {
    TVectorImageP frame = inbetween.tween(t);
    CHECK(gap(frame) < 0.01);
  }
  TVectorImageP end = inbetween.tween(1.0);
  CHECK(tdistance(end->getStroke(0)->getPoint(1),
                  end->getStroke(1)->getPoint(0)) < 0.01);
}

void retainedHostMeetsStationaryStem() {
  auto first = stemOnBase({50, 50}, {0, 0}, {-100, 0}, {300, 0});
  auto last  = stemOnBase({50, 50}, {0, 0}, {0, -300}, {0, 100});
  TInbetween inbetween(first, last);
  auto midpoint = inbetween.tween(0.5);
  inbetween.setRetainConnections(true);
  for (double t : {0.0, 0.25, 0.5, 0.75, 1.0}) {
    auto frame = inbetween.tween(t);
    CHECK(frame->getStroke(0)->getPoint(1) == TPointD(0, 0));
    double w, dist2;
    CHECK(frame->getStroke(1)->getNearestW(TPointD(0, 0), w, dist2) &&
          dist2 < 0.0001);
    if (t == 0.5) {
      CHECK(frame->getStroke(1)->getPoint(0) ==
            midpoint->getStroke(1)->getPoint(0));
      CHECK(frame->getStroke(1)->getPoint(1) ==
            midpoint->getStroke(1)->getPoint(1));
    }
  }
}

//! On a key, the pair stroke is the other key's stroke at this key's count.
void keysShowTheirPairStroke() {
  TVectorImageP a = newDrawing(), b = newDrawing();
  for (int k = 0; k < 3; ++k) addRect(a, 20 * k, 0, 10, 10);
  addRect(b, 0, 50, 10, 10);
  TXshSimpleLevel *sl = makeLevel({a, b});
  sl->addRef();
  TXsheet *xsh = new TXsheet;
  xsh->addRef();
  for (int r = 0; r < 4; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(1)));
  xsh->setCell(4, 0, TXshCell(sl, TFrameId(2)));
  xsh->getColumn(0)->getLevelColumn()->addShapeTween(TShapeTween(0, 4));

  // On B (1 stroke), the next stroke pairs with A's second.
  std::vector<ShapeTweens::PairStroke> pairs =
      ShapeTweens::getPairStrokes(xsh, 4, 0);
  CHECK(pairs.size() == 1 && pairs[0].m_index == 1 && pairs[0].m_row == 0 &&
        pairs[0].m_image->getStrokeCount() == 3);
  // A has more strokes than B: nothing left to pair with.
  CHECK(ShapeTweens::getPairStrokes(xsh, 0, 0).empty());
  // In-betweens are not keys.
  CHECK(ShapeTweens::getPairStrokes(xsh, 2, 0).empty());

  xsh->release();
  sl->release();
}

//! Increase and Decrease Step on chained tweens, the key between them ending
//! one and starting the other.
void stepsKeepChainedTweensValid() {
  std::vector<TVectorImageP> drawings = movingSquares(3);
  TXshSimpleLevel *sl                 = makeLevel(drawings);
  sl->addRef();
  TXsheet *xsh = new TXsheet;
  xsh->addRef();
  TXshLevelColumn *column = nullptr;
  // 1 on rows 0-2, 2 on rows 3-5, 3 on row 6: tweens 1 > 2 and 2 > 3.
  auto reset = [&]() {
    xsh->clearCells(0, 0, 20);
    for (int r = 0; r < 3; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(1)));
    for (int r = 3; r < 6; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(2)));
    xsh->setCell(6, 0, TXshCell(sl, TFrameId(3)));
    column = xsh->getColumn(0)->getLevelColumn();
    column->setShapeTweens({TShapeTween(0, 3), TShapeTween(3, 6)});
  };
  auto tweens = [&](int end1, int end2) {
    const std::vector<TShapeTween> &t = column->getShapeTweens();
    return t.size() == 2 && t[0].m_startRow == 0 && t[0].m_endRow == end1 &&
           t[1].m_startRow == end1 && t[1].m_endRow == end2 &&
           ShapeTweens::isValid(column, t[0]) &&
           ShapeTweens::isValid(column, t[1]);
  };

  // On the shared key: the tween ending there keeps it, the next lengthens.
  reset();
  int r1 = 3;
  xsh->increaseStepCells(3, 0, r1, 0);
  CHECK(tweens(3, 7));
  // On a tween: it lengthens, and the next moves down.
  reset();
  r1 = 2;
  xsh->increaseStepCells(0, 0, r1, 0);
  CHECK(tweens(4, 7));
  // Over the whole column.
  reset();
  r1 = 6;
  xsh->increaseStepCells(0, 0, r1, 0);
  CHECK(tweens(4, 8));

  // Decrease Step removes a held row, never a key: the tween shortens.
  reset();
  r1 = 5;
  xsh->decreaseStepCells(3, 0, r1, 0);
  CHECK(tweens(3, 5));
  reset();
  r1 = 6;
  xsh->decreaseStepCells(0, 0, r1, 0);
  CHECK(tweens(2, 4));

  xsh->release();
  sl->release();
}

//! A drawing substitution on a cell of a tween changes all the cells of its
//! key A, so the tween keeps one drawing.
void substitutionsChangeTheWholeKey() {
  std::vector<TVectorImageP> drawings = movingSquares(3);
  TXshSimpleLevel *sl                 = makeLevel(drawings);
  sl->addRef();
  TXsheet *xsh = new TXsheet;
  xsh->addRef();
  // 1 on rows 0-3, 2 on rows 4-9, 1 on row 10: tweens 1 > 2 and 2 > 1.
  for (int r = 0; r < 4; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(1)));
  for (int r = 4; r < 10; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(2)));
  xsh->setCell(10, 0, TXshCell(sl, TFrameId(1)));
  TXshLevelColumn *column = xsh->getColumn(0)->getLevelColumn();
  column->setShapeTweens({TShapeTween(0, 4), TShapeTween(4, 10)});
  auto keyRows = [&](int row, int startRow, int endRow) {
    int r0, r1;
    ShapeTweens::getKeyRows(xsh, row, 0, r0, r1);
    return r0 == startRow && r1 == endRow;
  };

  // The shared key, and an in-between of the tween it starts.
  CHECK(keyRows(4, 4, 10));
  CHECK(keyRows(7, 4, 10));
  CHECK(keyRows(2, 0, 4));
  CHECK(keyRows(10, 10, 11));  // after the tweens
  // Changing those cells keeps both tweens valid: 1 > 3 > 1.
  for (int r = 4; r < 10; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(3)));
  for (const TShapeTween &tween : column->getShapeTweens())
    CHECK(ShapeTweens::isValid(column, tween));
  // Passing through drawing 1 makes both tweens 1 > 1, invalid, yet the key
  // still changes as one, and the next drawing makes them valid again.
  for (int r = 4; r < 10; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(1)));
  CHECK(!ShapeTweens::isValid(column, column->getShapeTweens()[1]));
  CHECK(keyRows(7, 4, 10));
  CHECK(keyRows(2, 0, 4));
  for (int r = 4; r < 10; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(2)));
  for (const TShapeTween &tween : column->getShapeTweens())
    CHECK(ShapeTweens::isValid(column, tween));
  // A cell of a tween whose cells differ changes alone.
  xsh->setCell(4, 0, TXshCell(sl, TFrameId(3)));
  CHECK(keyRows(7, 7, 8));

  xsh->release();
  sl->release();
}

void tweensFollowInsertedAndRemovedCells() {
  std::vector<TVectorImageP> drawings = movingSquares(2);
  TXshSimpleLevel *sl                 = makeLevel(drawings);
  sl->addRef();
  TXsheet *xsh = new TXsheet;
  xsh->addRef();
  // A on rows 2-9, B on row 10.
  for (int r = 2; r < 10; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(1)));
  xsh->setCell(10, 0, TXshCell(sl, TFrameId(2)));
  TXshLevelColumn *column = xsh->getColumn(0)->getLevelColumn();
  TShapeTween tween(2, 10);
  tween.setPoseStep(2);  // poses on rows 4, 6 and 8
  CHECK(tween.m_holds == std::set<int>({3, 5, 7, 9}));
  column->addShapeTween(tween);
  auto only = [&]() {
    CHECK(column->getShapeTweens().size() == 1);
    return column->getShapeTweens().empty() ? TShapeTween()
                                            : column->getShapeTweens()[0];
  };
  auto range = [&](int start, int end, const std::set<int> &holds) {
    TShapeTween t = only();
    return t.m_startRow == start && t.m_endRow == end && t.m_holds == holds;
  };

  // Above the range: it moves.
  xsh->insertCells(0, 0, 3);
  CHECK(range(5, 13, {6, 8, 10, 12}));
  xsh->removeCells(0, 0, 3);
  CHECK(only() == tween);
  // At key A: it moves too.
  xsh->insertCells(2, 0, 1);
  CHECK(range(3, 11, {4, 6, 8, 10}));
  xsh->removeCells(2, 0, 1);
  CHECK(only() == tween);
  // Inside: it stretches.
  xsh->insertCells(5, 0, 2);
  CHECK(range(2, 12, {3, 7, 9, 11}));
  xsh->removeCells(5, 0, 2);
  CHECK(only() == tween);
  // At key B: B moves down, the range stretching over the new rows.
  xsh->insertCells(10, 0, 1);
  CHECK(range(2, 11, {3, 5, 7, 9}));
  xsh->removeCells(10, 0, 1);
  CHECK(only() == tween);
  // Below: nothing changes.
  xsh->insertCells(11, 0, 4);
  CHECK(only() == tween);

  // A new insert stretches the range without reviving removed holds. Undo
  // owns the snapshot that restores them.
  ShapeTweens::ColumnSnapshot beforeRemoval;
  beforeRemoval.capture(xsh, 0);
  std::vector<TXshCell> cells(3);
  xsh->getCells(4, 0, 3, cells.data());
  xsh->removeCells(4, 0, 3);
  CHECK(range(2, 7, {3, 4, 6}));
  CHECK(ShapeTweens::isValid(column, only()));
  xsh->insertCells(4, 0, 3);
  xsh->setCells(4, 0, 3, cells.data());
  CHECK(range(2, 10, {3, 7, 9}));
  beforeRemoval.restore(xsh);
  CHECK(only() == tween);

  // Removing key B leaves a broken range which comes back.
  TXshCell b = xsh->getCell(10, 0);
  xsh->removeCells(10, 0, 1);
  CHECK(!ShapeTweens::isValid(column, only()));
  xsh->insertCells(10, 0, 1);
  xsh->setCell(10, 0, b);
  beforeRemoval.restore(xsh);
  CHECK(only() == tween && ShapeTweens::isValid(column, tween));

  // Removing the whole range drops the tween; inserting it back restores it.
  cells.resize(10);
  xsh->getCells(1, 0, 10, cells.data());
  xsh->removeCells(1, 0, 10);
  CHECK(column->getShapeTweens().empty());
  xsh->insertCells(1, 0, 10);
  xsh->setCells(1, 0, 10, cells.data());
  CHECK(column->getShapeTweens().empty());
  beforeRemoval.restore(xsh);
  CHECK(only() == tween);
  // And again after a redo and a second undo.
  xsh->removeCells(1, 0, 10);
  xsh->insertCells(1, 0, 10);
  xsh->setCells(1, 0, 10, cells.data());
  beforeRemoval.restore(xsh);
  CHECK(only() == tween);

  // Tweens travelling with copied cells.
  CHECK(column->getShapeTweensWithin(3, 20).empty());
  std::vector<TShapeTween> copied = column->getShapeTweensWithin(1, 10);
  CHECK(copied.size() == 1 && copied[0].m_startRow == 1 &&
        copied[0].m_endRow == 9 && copied[0].m_holds.count(2));
  column->addShapeTweensAt(30, copied);
  CHECK(column->getShapeTweens().size() == 2);
  CHECK(column->getShapeTween(31) && column->getShapeTween(31)->m_endRow == 39);
  column->removeShapeTweensWithin(30, 10);
  CHECK(only() == tween);

  // The same in-between can be made from the keys alone, to bake it.
  TImageP shown = ShapeTweens::getTweenedImage(xsh, 6, 0);
  CHECK(shown &&
        ShapeTweens::generate(TXshCell(sl, TFrameId(1)),
                              TXshCell(sl, TFrameId(2)), tween, 6) == shown);
  CHECK(!ShapeTweens::generate(TXshCell(sl, TFrameId(1)),
                               TXshCell(sl, TFrameId(2)), tween, 3));

  xsh->release();
  sl->release();
}

void undoRestoresTheTweenDisplacedByPaste() {
  auto drawings          = movingSquares(3);
  TXshSimpleLevel *level = makeLevel(drawings);
  level->addRef();
  TXsheet *xsh = new TXsheet;
  xsh->addRef();
  const TXshCell a(level, TFrameId(1)), b(level, TFrameId(2));
  for (int row = 0; row < 10; ++row) xsh->setCell(row, 0, a);
  xsh->setCell(10, 0, b);
  auto *column = xsh->getColumn(0)->getLevelColumn();
  TShapeTween original(0, 10);
  original.m_easing = TInbetween::EaseInInterpolation;
  original.setHolds(4, 5, true);
  column->addShapeTween(original);

  ShapeTweens::ColumnSnapshot beforePaste;
  beforePaste.capture(xsh, 0);
  const TShapeTween copied(0, 3);
  const TXshCell c(level, TFrameId(3));
  const TXshCell pasted[] = {a, a, a, c};
  for (int pass = 0; pass < 2; ++pass) {
    xsh->insertCells(3, 0, 4);
    xsh->setCells(3, 0, 4, pasted);
    column->removeShapeTweensWithin(3, 4);
    column->addShapeTweensAt(3, {copied});
    CHECK(column->getShapeTween(0) == nullptr);
    CHECK(column->getShapeTween(3) != nullptr);

    xsh->removeCells(3, 0, 4);
    beforePaste.restore(xsh);
    CHECK(column->getShapeTweens() == std::vector<TShapeTween>({original}));
    CHECK(ShapeTweens::isValid(column, original));
  }
  xsh->release();
  level->release();
}

//! Rolling cells back restores them but not the tweens: undo needs the
//! snapshot.
void undoRestoresTheTweenRolledUp() {
  auto drawings          = movingSquares(2);
  TXshSimpleLevel *level = makeLevel(drawings);
  level->addRef();
  TXsheet *xsh = new TXsheet;
  xsh->addRef();
  const TXshCell a(level, TFrameId(1)), b(level, TFrameId(2));
  for (int row = 3; row < 10; ++row) xsh->setCell(row, 0, a);
  for (int row = 10; row < 13; ++row) xsh->setCell(row, 0, b);
  auto *column = xsh->getColumn(0)->getLevelColumn();
  TShapeTween original(3, 10);
  original.setHolds(5, 5, true);
  column->addShapeTween(original);

  ShapeTweens::ColumnSnapshot beforeRoll;
  beforeRoll.capture(xsh, 0);
  xsh->rollupCells(3, 0, 12, 0);
  xsh->rolldownCells(3, 0, 12, 0);
  for (int row = 3; row < 13; ++row)
    CHECK(xsh->getCell(row, 0) == (row < 10 ? a : b));
  CHECK(column->getShapeTweens() != std::vector<TShapeTween>({original}));
  beforeRoll.restore(xsh);
  CHECK(column->getShapeTweens() == std::vector<TShapeTween>({original}));
  xsh->release();
  level->release();
}

void splittingATweenKeepsItsSettings() {
  TShapeTween tween(2, 10);
  tween.m_easing                  = TInbetween::EaseInInterpolation;
  tween.m_retainConnections       = true;
  tween.m_holds                   = {3, 6, 8};
  std::vector<TShapeTween> halves = ShapeTweens::split(tween, 6);
  CHECK(halves.size() == 2);
  if (halves.size() != 2) return;
  const TShapeTween &left = halves[0], &right = halves[1];
  CHECK(left.m_startRow == 2 && left.m_endRow == 6);
  CHECK(right.m_startRow == 6 && right.m_endRow == 10);
  CHECK(left.m_holds == std::set<int>({3}) &&
        right.m_holds == std::set<int>({8}));
  CHECK(left.m_easing == tween.m_easing && right.m_easing == tween.m_easing);
  CHECK(left.m_retainConnections && right.m_retainConnections);
  // A half without in-between rows is no tween.
  CHECK(ShapeTweens::split(tween, 3).size() == 1);
  CHECK(ShapeTweens::split(tween, 9).size() == 1);
}

//! Collects what the viewer would draw.
class Collector final : public Stage::Visitor {
public:
  std::vector<std::pair<int, TImageP>> m_players;  // row and image

  Collector(const ImagePainter::VisualSettings &vs) : Stage::Visitor(vs) {}

  void onImage(const Stage::Player &player) override {
    m_players.push_back(std::make_pair(player.m_frame, player.image()));
  }
  void onRasterImage(TRasterImage *, const Stage::Player &) override {}
  void enableMask() override {}
  void disableMask() override {}
  void beginMask() override {}
  void endMask() override {}
};

void theViewerShowsGeneratedFrames() {
  std::vector<TVectorImageP> drawings = movingSquares(2);
  TXshSimpleLevel *sl                 = makeLevel(drawings);
  sl->addRef();
  ToonzScene scene;
  TXsheet *xsh = scene.getXsheet();
  for (int r = 0; r < 4; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(1)));
  xsh->setCell(4, 0, TXshCell(sl, TFrameId(2)));
  TXshLevelColumn *column = xsh->getColumn(0)->getLevelColumn();
  TShapeTween tween(0, 4);
  tween.m_holds.insert(3);
  column->addShapeTween(tween);

  // Onion skin shows the two rows before the current one.
  OnionSkinMask osm;
  osm.setMos(-1, true);
  osm.setMos(-2, true);
  osm.enable(true);
  osm.setShiftTraceStatus(OnionSkinMask::DISABLED);
  OnionSkinMask none;
  none.setShiftTraceStatus(OnionSkinMask::DISABLED);
  auto visit = [&](int row, const OnionSkinMask &mask) {
    ImagePainter::VisualSettings vs;
    Collector collector(vs);
    Stage::VisitArgs args;
    args.m_scene = &scene;
    args.m_xsh   = xsh;
    args.m_row   = row;
    args.m_col   = 0;
    args.m_osm   = &mask;
    Stage::visit(collector, args);
    return collector.m_players;
  };
  auto tweened = [&](int row) {
    return ShapeTweens::getTweenedImage(xsh, row, 0);
  };

  auto players = visit(0, none);
  CHECK(players.size() == 1 && players[0].second == TImageP(drawings[0]));
  players = visit(2, none);
  CHECK(players.size() == 1 && players[0].second == tweened(2));
  players = visit(2, osm);
  CHECK(players.size() == 3);
  for (const auto &p : players)
    CHECK(p.second == (p.first == 0 ? TImageP(drawings[0]) : tweened(p.first)));
  // A hold looks like the pose before it: the camera box follows the pose too.
  CHECK(tweened(3) == tweened(2));
  TRectD box = xsh->getBBox(2);
  CHECK(std::abs(box.x0 - tweened(2)->getBBox().x0) < 1e-6);

  sl->release();
}

void tweensAreSavedAsText() {
  TShapeTween a(0, 9), b(9, 20);
  a.m_holds             = {2, 4, 6, 8};
  b.m_easing            = TInbetween::EaseInOutInterpolation;
  b.m_retainConnections = true;
  std::string str       = TShapeTween::toString({a, b});
  CHECK(str == "v1|0,9,linear;h=2 4 6 8|9,20,easeInOut;c=1");
  std::vector<TShapeTween> read = TShapeTween::fromString(str);
  CHECK(read.size() == 2 && read[0] == a && read[1] == b);
  CHECK(TShapeTween::fromString("").empty());
  CHECK(TShapeTween::fromString("v9|0,9,linear").empty());
  // Junk is skipped.
  read = TShapeTween::fromString("v1|x|3,1,linear|0,4,?;z=1;h=9 a");
  CHECK(read.size() == 1 && read[0] == TShapeTween(0, 4));
}

//! Whether two drawings have the same strokes and fills.
bool sameDrawing(const TVectorImageP &a, const TVectorImageP &b) {
  if (!a || !b || a->getStrokeCount() != b->getStrokeCount() ||
      a->getRegionCount() != b->getRegionCount())
    return false;
  for (UINT i = 0; i < a->getStrokeCount(); ++i) {
    const TStroke *sa = a->getStroke(i), *sb = b->getStroke(i);
    if (sa->getControlPointCount() != sb->getControlPointCount()) return false;
    for (int c = 0; c < sa->getControlPointCount(); ++c)
      if (sa->getControlPoint(c) != sb->getControlPoint(c)) return false;
  }
  for (UINT i = 0; i < a->getRegionCount(); ++i)
    if (a->getRegion(i)->getStyle() != b->getRegion(i)->getStyle())
      return false;
  return true;
}

void aReusedInbetweenerMatchesANewOne() {
  std::vector<TVectorImageP> keys = movingSquares(2);
  addRect(keys[0], 5, 5, 10, 10);
  addRect(keys[1], 150, 50, 20, 5);
  paint(keys[0], 10, 10, Blue);
  paint(keys[1], 160, 52, Blue);

  TInbetween reused(keys[0]->clone(), keys[1]->clone());
  reused.setRetainConnections(true);
  reused.tween(0.75);
  for (double t : {0.25, 0.5, 0.75}) {
    TInbetween fresh(keys[0]->clone(), keys[1]->clone());
    fresh.setRetainConnections(true);
    TVectorImageP frame = reused.tween(t);
    CHECK(frame->getRegionCount() > 0);
    CHECK(sameDrawing(frame, fresh.tween(t)));
  }
}

void outlineEditsInvalidateFramesAndAliases() {
  auto drawings       = movingSquares(2);
  TXshSimpleLevel *sl = makeLevel(drawings);
  sl->addRef();
  TXsheet *xsh = new TXsheet;
  xsh->addRef();
  for (int r = 0; r < 4; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(1)));
  xsh->setCell(4, 0, TXshCell(sl, TFrameId(2)));
  auto *column = xsh->getColumn(0)->getLevelColumn();
  column->addShapeTween(TShapeTween(0, 4));

  const auto alias       = ShapeTweens::getFrameAlias(column, 2);
  TVectorImageP original = ShapeTweens::getTweenedImage(column, 2);
  CHECK(original);
  if (original) {
    auto &outline      = drawings[0]->getStroke(0)->outlineOptions();
    outline.m_capStyle = outline.m_capStyle == TStroke::OutlineOptions::BUTT_CAP
                             ? TStroke::OutlineOptions::ROUND_CAP
                             : TStroke::OutlineOptions::BUTT_CAP;
    ++outline.m_patternFrameOffset;
    TVectorImageP updated = ShapeTweens::getTweenedImage(column, 2);
    CHECK(ShapeTweens::getFrameAlias(column, 2) != alias);
    CHECK(updated && updated != original);
    if (updated) {
      const auto &actual = updated->getStroke(0)->outlineOptions();
      CHECK(actual.m_capStyle == outline.m_capStyle);
      CHECK(actual.m_patternFrameOffset == outline.m_patternFrameOffset);
    }
  }
  xsh->release();
  sl->release();
}

void framesStayWhileADragEditsAKey() {
  std::vector<TVectorImageP> drawings = movingSquares(2);
  TXshSimpleLevel *sl                 = makeLevel(drawings);
  sl->addRef();
  TXsheet *xsh = new TXsheet;
  xsh->addRef();
  for (int r = 0; r < 4; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(1)));
  xsh->setCell(4, 0, TXshCell(sl, TFrameId(2)));
  xsh->getColumn(0)->getLevelColumn()->addShapeTween(TShapeTween(0, 4));

  TImageP before = ShapeTweens::getTweenedImage(xsh, 2, 0);
  CHECK(before);
  CHECK(!ShapeTweens::setEditing(true));
  drawings[1]->transform(TTranslation(0, 100));
  // Shown frames stay; others are made as usual.
  CHECK(ShapeTweens::getTweenedImage(xsh, 2, 0) == before);
  TImageP other = ShapeTweens::getTweenedImage(xsh, 3, 0);
  CHECK(other && TVectorImageP(other)->getBBox().y1 > 60);
  // The end of the drag tells they were shown, and frames follow the keys.
  CHECK(ShapeTweens::setEditing(false));
  CHECK(!ShapeTweens::setEditing(false));
  TImageP after = ShapeTweens::getTweenedImage(xsh, 2, 0);
  CHECK(after && after != before && TVectorImageP(after)->getBBox().y1 > 40);

  xsh->release();
  sl->release();
}

void keyScopesShowTheSameFrames() {
  std::vector<TVectorImageP> drawings = movingSquares(2);
  TXshSimpleLevel *sl                 = makeLevel(drawings);
  sl->addRef();
  TXsheet *xsh = new TXsheet;
  xsh->addRef();
  for (int r = 0; r < 4; ++r) xsh->setCell(r, 0, TXshCell(sl, TFrameId(1)));
  xsh->setCell(4, 0, TXshCell(sl, TFrameId(2)));
  TXshLevelColumn *column = xsh->getColumn(0)->getLevelColumn();
  column->addShapeTween(TShapeTween(0, 4));

  std::vector<TImageP> outside;
  for (int r = 1; r < 4; ++r)
    outside.push_back(ShapeTweens::getTweenedImage(xsh, r, 0));
  {
    ShapeTweens::KeyScope scope;
    ShapeTweens::KeyScope nested;
    for (int r = 1; r < 4; ++r)
      CHECK(ShapeTweens::getTweenedImage(xsh, r, 0) == outside[r - 1]);
    CHECK(ShapeTweens::getFrameAlias(column, 2) ==
          ShapeTweens::getFrameAlias(column, 2));
  }
  // Once closed, edits are seen again.
  drawings[1]->transform(TTranslation(0, 100));
  TImageP moved = ShapeTweens::getTweenedImage(xsh, 2, 0);
  CHECK(moved && moved != outside[1] &&
        TVectorImageP(moved)->getBBox().y1 > 40);

  // A new pass rechecks the range after an exposure edit.
  xsh->setCell(1, 0, TXshCell(sl, TFrameId(2)));
  {
    ShapeTweens::KeyScope scope;
    CHECK(!ShapeTweens::isValid(column, *column->getShapeTween(2)));
    CHECK(ShapeTweens::getFrameAlias(column, 2).empty());
    CHECK(!ShapeTweens::getTweenedImage(xsh, 3, 0));
  }
  xsh->setCell(1, 0, TXshCell(sl, TFrameId(1)));
  {
    ShapeTweens::KeyScope scope;
    CHECK(ShapeTweens::isValid(column, *column->getShapeTween(2)));
    CHECK(ShapeTweens::getTweenedImage(xsh, 2, 0) == moved);
  }

  xsh->release();
  sl->release();
}

//------------------------------------------------------------------------------

//! Undos of baked drawings are sized by them, so a few don't fill the history.
void bakedDrawingsAreMeasured() {
  std::vector<TVectorImageP> drawings = movingSquares(2);
  TVectorImageP frame = TInbetween(drawings[0], drawings[1]).tween(0.5);
  int size            = ShapeTweens::imageMemorySize(frame);
  CHECK(size > 0 && size < 64 * 1024);
  addRect(frame, 0, 100, 40, 40);
  CHECK(ShapeTweens::imageMemorySize(frame) > size);
  CHECK(ShapeTweens::imageMemorySize(TImageP()) == 0);
}

}  // namespace

int main(int argc, char *argv[]) {
  QGuiApplication app(argc, argv);
  g_palette = makePalette();

  columnsEvaluateTweens();
  inBetweensMatchTheInbetweenCommand();
  inBetweensCanRetainConnections();
  retainedEndsSlideFromTheMiddleToTheEnd();
  retainedHostMeetsStationaryStem();
  keysShowTheirPairStroke();
  tweensFollowInsertedAndRemovedCells();
  stepsKeepChainedTweensValid();
  substitutionsChangeTheWholeKey();
  undoRestoresTheTweenDisplacedByPaste();
  undoRestoresTheTweenRolledUp();
  splittingATweenKeepsItsSettings();
  theViewerShowsGeneratedFrames();
  tweensAreSavedAsText();
  aReusedInbetweenerMatchesANewOne();
  outlineEditsInvalidateFramesAndAliases();
  framesStayWhileADragEditsAKey();
  keyScopesShowTheSameFrames();
  bakedDrawingsAreMeasured();
  return testing::testResult("shape tween");
}
