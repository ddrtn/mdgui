#pragma once

#include "document/document_index.h"

#include <QObject>
#include <QPointF>
#include <QTimer>
#include <optional>

class QAction;
class MarkdownEditor;
class MarkdownPreview;
class QDockWidget;
class QMainWindow;
class QSettings;
class QTreeWidget;
class QTreeWidgetItem;

class DocumentNavigation : public QObject {
    Q_OBJECT
public:
    DocumentNavigation(QMainWindow* window, MarkdownEditor* editor, MarkdownPreview* preview,
                       QSettings& settings);
    QDockWidget* dock() const;
    QAction* syncAction() const;
    const DocumentIndex& index() const;
    void refresh();
    void reset();

signals:
    void indexChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class Pane { Editor, Preview };
    void bindPreview();
    void selectSection(int position);
    void navigate(QTreeWidgetItem* item);
    void scrolled(Pane pane);
    void synchronize();
    bool current() const;
    qreal previewY(int sourcePosition) const;
    int sourcePosition(qreal previewY) const;
    QList<QPointF> landmarks() const;

    MarkdownEditor* m_editor;
    MarkdownPreview* m_preview;
    QDockWidget* m_dock;
    QTreeWidget* m_tree;
    QAction* m_sync;
    QTimer m_indexTimer;
    QTimer m_scrollTimer;
    DocumentIndex m_index;
    QList<QTreeWidgetItem*> m_items;
    Pane m_origin = Pane::Editor;
    int m_revision = -1;
    bool m_guard = false;
    bool m_bound = false;
    std::optional<int> m_pendingNavigation;
};
