#pragma once

#include <QString>

class DocumentRecovery;
class QWidget;

QString chooseRecoveryEntry(DocumentRecovery& recovery, QWidget* parent, bool startup);
