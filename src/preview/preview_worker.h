#pragma once

#include <QFont>
#include <QMutex>
#include <QTextOption>
#include <QThread>
#include <QWaitCondition>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QTextDocument;
class MermaidRenderer;

struct PreviewRequest {
    quint64 generation = 0;
    QString source;
    QString documentPath;
    QString styleSheet;
    QFont font;
    QTextOption textOption;
    int width = 0;
    int dpiX = 96;
    int dpiY = 96;
    bool dark = false;
    qreal pixelRatio = 1;
    QString mermaidProgram;
};

struct PreparedPreview {
    quint64 generation = 0;
    std::unique_ptr<QTextDocument> document;
};

std::unique_ptr<QTextDocument> preparePreview(const PreviewRequest& request,
                                            const std::function<bool()>& cancelled,
                                            MermaidRenderer* mermaidRenderer = nullptr);

// At most one running request, one pending snapshot and one completed result.
// Completed documents are pushed to the GUI thread before ready() is emitted.
class PreviewWorker : public QThread {
    Q_OBJECT

public:
    PreviewWorker();
    ~PreviewWorker() override;
    void submit(PreviewRequest request);
    void cancel(quint64 generation);
    PreparedPreview takeResult();

signals:
    void ready();

protected:
    void run() override;

private:
    QMutex m_mutex;
    QWaitCondition m_changed;
    std::optional<PreviewRequest> m_pending;
    PreparedPreview m_result;
    std::atomic<quint64> m_generation{0};
    bool m_stopping = false;
};
