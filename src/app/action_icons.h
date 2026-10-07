#pragma once

#include <QIcon>
#include <QString>

class QAction;

// Original 24px SVG artwork, tinted from the current application palette.
QIcon actionIcon(const QString& name);
void setActionIcon(QAction* action, const QString& name);
