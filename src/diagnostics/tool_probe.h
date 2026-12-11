#pragma once

#include <QObject>
#include <QList>
#include <QStringList>
#include <QProcess>
#include <QTimer>

struct ToolSpec { QString name; QString program; QStringList arguments = {"--version"}; };
struct ToolResult { ToolSpec tool; QString status; QString output; bool success = false; };

// Sequential, bounded version queries; never invokes a shell or conversion.
class ToolProbe : public QObject {
    Q_OBJECT
public:
    explicit ToolProbe(QList<ToolSpec> tools, QObject* parent = nullptr, int timeoutMs = 3000);
    ~ToolProbe() override;
    void start();
    const QList<ToolResult>& results() const;
signals:
    void updated();
    void completed();
private:
    void next();
    void collectOutput();
    void finish(bool success, const QString& status);
    QList<ToolSpec> m_tools;
    QList<ToolResult> m_results;
    QProcess m_process;
    QTimer m_timer;
    QByteArray m_output;
    QString m_stopReason;
    bool m_active = false;
    bool m_started = false;
};
