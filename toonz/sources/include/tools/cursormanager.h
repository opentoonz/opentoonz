#pragma once

#ifndef CURSORMANAGER_H
#define CURSORMANAGER_H

#include "tcommon.h"

#include <QCursor>

#undef DVAPI
#undef DVVAR
// cursormanager.cpp is also compiled into toonzqt, which cannot link
// against tnztools, so both libraries export these functions.
#if defined(TNZTOOLS_EXPORTS) || defined(TOONZQT_EXPORTS)
#define DVAPI DV_EXPORT_API
#define DVVAR DV_EXPORT_VAR
#else
#define DVAPI DV_IMPORT_API
#define DVVAR DV_IMPORT_VAR
#endif

class QWidget;

DVAPI void setToolCursor(QWidget *viewer, int cursorId);
DVAPI QCursor getToolCursor(int cursorId);

#endif  // CURSORMANAGER_H
