#pragma once

#include <QObject>
#include <QList>
#include <QStringList>
#include <QProcess>
#include <QTimer>
#include <QTemporaryDir>
#include <memory>

class ExportService;

enum class ToolCheck { Version, Readers, Writers, Options, Latex, Mermaid, Pdf, PandocPdf };
struct ToolSpec {
    QString name;
    QString program;
    QStringList arguments = {"--version"};
    ToolCheck check = ToolCheck::Version;
    QByteArray input = {};
    qsizetype outputLimit = 16 * 1024;
    int timeoutMs = 0;
    QString pdfEngine = {};
};
struct ToolResult { ToolSpec tool; QString status; QString output; bool success = false; QString diagnostics = {}; QByteArray artifact = {}; };

// Bounded diagnostics without a shell or user document. PDF checks use built-in samples.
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
    QTemporaryDir m_directory;
    std::unique_ptr<QTemporaryDir> m_pdfDirectory;
    std::unique_ptr<ExportService> m_export;
    QByteArray m_artifact;
    int m_timeoutMs;
    QByteArray m_output;
    QByteArray m_error;
    QString m_stopReason;
    bool m_active = false;
    bool m_started = false;
};
