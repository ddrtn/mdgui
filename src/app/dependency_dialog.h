#pragma once
#include <QDialog>
#include "diagnostics/tool_probe.h"

class QPlainTextEdit;
class DependencyDialog : public QDialog {
    Q_OBJECT
public:
    DependencyDialog(QList<ToolSpec> tools, const QString& availability, QWidget* parent = nullptr);
private:
    void refresh();
    ToolProbe* m_probe;
    QPlainTextEdit* m_report;
    QString m_availability;
    bool m_complete = false;
};
