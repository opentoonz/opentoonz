#include "toonzqt/tabbar.h"

#include <QApplication>
#include <QDebug>
#include <QImage>
#include <QPixmap>

namespace {

// grab() paints synchronously, including when called from currentChanged.
bool hasMarker(DVGui::TabBar &bar) {
  const QImage image = bar.grab().toImage();
  if (image.isNull()) qFatal("Could not render the tab bar");
  for (int y = 0; y < image.height(); ++y)
    for (int x = 0; x < image.width(); ++x)
      if (image.pixel(x, y) == qRgb(241, 23, 177)) return true;
  return false;
}

}  // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  DVGui::TabBar bar;
  bar.resize(360, 40);
  bar.show();
  app.processEvents();

  // The first addTab() can emit currentChanged before it returns (#7277).
  // Catch a late icon insertion even if the bounds check skips that paint.
  bool painted          = false;
  const auto connection = QObject::connect(
      &bar, &QTabBar::currentChanged, &bar,
      [&](int) { painted = hasMarker(bar); }, Qt::DirectConnection);
  bar.addIconTab("marker", "Selected");
  QObject::disconnect(connection);
  if (!painted) qFatal("Selected icon missing during first insertion");

  bar.addSimpleTab("Settings");
  // A plain QTabBar tab has no corresponding pair of pixmaps. Exercise
  // both its selected and unselected paint paths.
  bar.addTab("Plain");
  bar.setCurrentIndex(2);
  if (hasMarker(bar)) qFatal("Unselected icon should be empty");
  bar.resize(280, 36);
  bar.setCurrentIndex(0);
  if (!hasMarker(bar)) qFatal("Icon lost after changing selection");

  // Rebuild with a text tab first, as when switching Style Editor modes.
  bar.clearTabBar();
  bar.addSimpleTab("Color");
  bar.addIconTab("marker", "Selected");
  if (hasMarker(bar)) qFatal("Stale icon after clearing tabs");
  bar.setCurrentIndex(1);
  if (!hasMarker(bar)) qFatal("Icon missing after rebuilding tabs");
  return 0;
}
