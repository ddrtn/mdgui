#pragma once
#include <QString>
class QSettings;
class QWidget;
void showDocumentPrintDialog(QString source, QString sourcePath, QSettings& settings,
                             bool preview, QWidget* parent);
