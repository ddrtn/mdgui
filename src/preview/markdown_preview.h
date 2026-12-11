#pragma once

#include <QTextBrowser>
#include <QTimer>
#include <memory>

class PreviewWorker;
class QResizeEvent;
class QContextMenuEvent;
class QMouseEvent;
class QTextImageFormat;

class MarkdownPreview : public QTextBrowser {
    Q_OBJECT

public:
    explicit MarkdownPreview(QWidget* parent = nullptr);
    ~MarkdownPreview() override;
    void render(const QString& source, const QString& documentPath);
    void invalidate();
    void setMermaidProgram(const QString& program);
    void reset();
    bool isRendering() const;
    void navigateToAnchor(const QString& anchor);
    const QString& displayedSource() const;

signals:
    void markdownLinkRequested(const QString& path, const QString& fragment);
    void externalLinkRequested(const QUrl& url);
    void renderingChanged(bool rendering);
    void rendered();

protected:
    void changeEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    void navigate(const QUrl& url);
    void updateStyle();
    void acceptPrepared();
    void installDocument(std::unique_ptr<QTextDocument> document);
    void setRendering(bool rendering);
    bool imageAt(const QPoint& position, QTextImageFormat* format) const;
    void showImage(const QTextImageFormat& format);
    QString styleSheetForPalette() const;
    std::unique_ptr<PreviewWorker> m_worker;
    QTimer m_resizeTimer;
    QString m_source;
    QString m_mermaidProgram;
    QString m_displayedSource;
    QString m_documentPath;
    QString m_pendingAnchor;
    quint64 m_generation = 0;
    bool m_rendering = false;
    bool m_hasSnapshot = false;
    bool m_installing = false;
    bool m_largeDocument = false;
};
