#pragma once
#include <QDialog>
#include "diagnostics/tool_probe.h"

class QPlainTextEdit;
class DependencyDialog : public QDialog {
    Q_OBJECT
public:
    DependencyDialog(QList<ToolSpec> tools, const QString& availability, QWidget* parent = nullptr);
    void restart(QList<ToolSpec> tools, const QString& availability);
signals:
    void pathsRequested();
private:
    void refresh();
    ToolProbe* m_probe;
    QPlainTextEdit* m_report;
    QString m_availability;
    bool m_complete = false;
};
