#include "document_navigation.h"
#include "editor/markdown_editor.h"
#include "preview/markdown_preview.h"

#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QDockWidget>
#include <QEvent>
#include <QMainWindow>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QTextBlock>
#include <QTextDocument>
#include <QTreeWidget>
#include <algorithm>

DocumentNavigation::DocumentNavigation(QMainWindow* window, MarkdownEditor* editor,
                                       MarkdownPreview* preview, QSettings& settings)
    : QObject(window), m_editor(editor), m_preview(preview),
      m_dock(new QDockWidget(tr("Оглавление"), window)), m_tree(new QTreeWidget(m_dock)),
      m_sync(new QAction(tr("Связанная прокрутка"), this))
{
    setObjectName(QStringLiteral("documentNavigation"));
    m_dock->setObjectName(QStringLiteral("outlineDock"));
    m_dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    m_tree->setObjectName(QStringLiteral("documentOutline"));
    m_tree->setAccessibleName(tr("Оглавление текущего документа"));
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setTextElideMode(Qt::ElideRight);
    m_dock->setWidget(m_tree);
    window->addDockWidget(Qt::LeftDockWidgetArea, m_dock);
    m_dock->toggleViewAction()->setObjectName(QStringLiteral("outlineAction"));
    m_sync->setObjectName(QStringLiteral("syncScrollAction"));
    m_sync->setCheckable(true);
    m_sync->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+S")));
    m_sync->setStatusTip(tr("Согласовать прокрутку редактора и превью по разделам документа"));
    m_sync->setChecked(settings.value(QStringLiteral("navigation/syncScroll"), false).toBool());
    connect(m_sync, &QAction::toggled, this, [this, &settings](bool checked) {
        settings.setValue(QStringLiteral("navigation/syncScroll"), checked);
        m_scrollTimer.stop();
        if (checked) { synchronize(); }
    });
    m_indexTimer.setSingleShot(true);
    m_indexTimer.setInterval(250);
    m_scrollTimer.setSingleShot(true);
    m_scrollTimer.setInterval(16);
    connect(&m_indexTimer, &QTimer::timeout, this, &DocumentNavigation::refresh);
    connect(&m_scrollTimer, &QTimer::timeout, this, &DocumentNavigation::synchronize);
    connect(m_editor, &QPlainTextEdit::textChanged, this, [this] {
        m_bound = false;
        // setPlainText() may reset QTextDocument::revision() when a new file is
        // opened; revision equality alone cannot identify the indexed snapshot.
        m_revision = -1;
        m_origin = Pane::Editor;
        m_pendingNavigation.reset();
        m_tree->setEnabled(false);
        m_scrollTimer.stop();
        m_indexTimer.start();
    });
    connect(m_editor, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        if (!m_guard && m_revision == m_editor->document()->revision()) {
            selectSection(m_editor->textCursor().position());
        }
    });
    connect(m_editor->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this] { scrolled(Pane::Editor); });
    connect(m_preview->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this] { scrolled(Pane::Preview); });
    connect(m_preview, &MarkdownPreview::renderingChanged, this, [this](bool rendering) {
        if (rendering) { m_bound = false; m_scrollTimer.stop(); }
    });
    connect(m_preview, &MarkdownPreview::rendered, this, &DocumentNavigation::bindPreview);
    connect(m_tree, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem* item) { if (!m_guard) { navigate(item); } });
    // Clicking the already selected section must navigate again, too.
    connect(m_tree, &QTreeWidget::itemActivated, this,
            [this](QTreeWidgetItem* item) { navigate(item); });
    connect(m_tree, &QTreeWidget::itemClicked, this,
            [this](QTreeWidgetItem* item) { navigate(item); });
    for (auto* pane : {static_cast<QWidget*>(m_editor), static_cast<QWidget*>(m_preview)}) {
        pane->installEventFilter(this);
    }
    refresh();
}

QDockWidget* DocumentNavigation::dock() const { return m_dock; }
QAction* DocumentNavigation::syncAction() const { return m_sync; }
const DocumentIndex& DocumentNavigation::index() const { return m_index; }

void DocumentNavigation::reset()
{
    m_indexTimer.stop(); m_scrollTimer.stop();
    m_revision = -1; m_bound = false; m_pendingNavigation.reset();
    m_origin = Pane::Editor;
    refresh();
}

bool DocumentNavigation::eventFilter(QObject* watched, QEvent* event)
{
    if ((watched == m_editor || watched == m_preview)
        && (event->type() == QEvent::Show || event->type() == QEvent::Hide)) {
        m_sync->setEnabled(!m_editor->isHidden() && !m_preview->isHidden());
        m_scrollTimer.stop();
    }
    return QObject::eventFilter(watched, event);
}

void DocumentNavigation::refresh()
{
    m_indexTimer.stop();
    if (m_revision == m_editor->document()->revision()) { bindPreview(); return; }
    const QScopedValueRollback<bool> guard(m_guard, true);
    QString source = m_editor->document()->toRawText();
    source.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    m_index = DocumentIndex::build(source);
    m_revision = m_editor->document()->revision();
    const QSignalBlocker blocker(m_tree);
    m_tree->clear();
    m_items.clear();
    QList<QTreeWidgetItem*> ancestors;
    for (int i = 0; i < m_index.headings.size(); ++i) {
        const auto& heading = m_index.headings[i];
        while (!ancestors.isEmpty()
               && ancestors.last()->data(0, Qt::UserRole + 1).toInt() >= heading.level) {
            ancestors.removeLast();
        }
        auto* item = new QTreeWidgetItem;
        item->setText(0, heading.title.isEmpty() ? tr("Без названия") : heading.title);
        item->setData(0, Qt::UserRole, i);
        item->setData(0, Qt::UserRole + 1, heading.level);
        item->setToolTip(0, tr("H%1 · строка %2\n%3").arg(heading.level)
            .arg(m_editor->document()->findBlock(heading.start).blockNumber() + 1).arg(item->text(0)));
        if (ancestors.isEmpty()) { m_tree->addTopLevelItem(item); }
        else { ancestors.last()->addChild(item); }
        ancestors.append(item);
        m_items.append(item);
    }
    m_tree->expandAll();
    m_tree->setEnabled(true);
    m_tree->setToolTip(m_items.isEmpty() ? tr("В документе нет заголовков H1–H6.") : QString());
    selectSection(m_editor->textCursor().position());
    bindPreview();
    emit indexChanged();
}

void DocumentNavigation::bindPreview()
{
    m_bound = m_revision == m_editor->document()->revision() && !m_preview->isRendering()
        && m_index.source == m_preview->displayedSource();
    if (!m_bound) { return; }
    m_index.bindPreview(*m_preview->document());
    if (m_pendingNavigation) {
        const QScopedValueRollback<bool> guard(m_guard, true);
        const int section = m_index.sectionAt(*m_pendingNavigation);
        if (section >= 0 && m_index.headings[section].previewPosition >= 0) {
            const auto block = m_preview->document()->findBlock(m_index.headings[section].previewPosition);
            m_preview->verticalScrollBar()->setValue(qRound(
                m_preview->document()->documentLayout()->blockBoundingRect(block).top()));
        }
        m_pendingNavigation.reset();
    } else if (m_guard) {
        if (m_sync->isChecked()) { m_scrollTimer.start(); }
    } else { synchronize(); }
}

void DocumentNavigation::selectSection(int position)
{
    const QScopedValueRollback<bool> guard(m_guard, true);
    const int section = m_index.sectionAt(position);
    m_tree->setCurrentItem(section >= 0 ? m_items.value(section) : nullptr);
}

void DocumentNavigation::navigate(QTreeWidgetItem* item)
{
    if (!item || m_revision != m_editor->document()->revision()) { return; }
    const int section = item->data(0, Qt::UserRole).toInt();
    if (section < 0 || section >= m_index.headings.size()) { return; }
    const QScopedValueRollback<bool> guard(m_guard, true);
    m_scrollTimer.stop();
    const auto& heading = m_index.headings[section];
    m_pendingNavigation.reset();
    auto cursor = m_editor->textCursor();
    cursor.setPosition(heading.start);
    m_editor->setTextCursor(cursor);
    m_editor->scrollToSourcePosition(heading.start);
    if (m_bound && !m_preview->isHidden() && heading.previewPosition >= 0) {
        const auto block = m_preview->document()->findBlock(heading.previewPosition);
        const qreal y = m_preview->document()->documentLayout()->blockBoundingRect(block).top();
        m_preview->verticalScrollBar()->setValue(qRound(y));
    } else {
        m_pendingNavigation = heading.start;
    }
    // Retain keyboard focus in the outline for Up/Down navigation.
}

bool DocumentNavigation::current() const
{
    return m_bound && m_revision == m_editor->document()->revision()
        && !m_preview->isRendering() && !m_editor->isHidden() && !m_preview->isHidden();
}

QList<QPointF> DocumentNavigation::landmarks() const
{
    QList<QPointF> points{{0, 0}};
    auto* layout = m_preview->document()->documentLayout();
    for (const auto& heading : m_index.headings) {
        if (heading.previewPosition < 0 || heading.start <= points.last().x()) { continue; }
        const auto block = m_preview->document()->findBlock(heading.previewPosition);
        const qreal y = layout->blockBoundingRect(block).top();
        if (y > points.last().y()) { points.append({static_cast<qreal>(heading.start), y}); }
    }
    if (static_cast<qreal>(m_index.source.size()) > points.last().x()) {
        points.append({static_cast<qreal>(m_index.source.size()), layout->documentSize().height()});
    }
    return points;
}

qreal DocumentNavigation::previewY(int sourcePosition) const
{
    const auto points = landmarks();
    for (int i = 1; i < points.size(); ++i) {
        if (sourcePosition <= points[i].x()) {
            const auto a = points[i - 1], b = points[i];
            return a.y() + (b.y() - a.y()) * (sourcePosition - a.x()) / (b.x() - a.x());
        }
    }
    return points.last().y();
}

int DocumentNavigation::sourcePosition(qreal y) const
{
    const auto points = landmarks();
    for (int i = 1; i < points.size(); ++i) {
        if (y <= points[i].y()) {
            const auto a = points[i - 1], b = points[i];
            return qRound(a.x() + (b.x() - a.x()) * (y - a.y()) / (b.y() - a.y()));
        }
    }
    return static_cast<int>(m_index.source.size());
}

void DocumentNavigation::scrolled(Pane pane)
{
    if (m_guard || (pane == Pane::Preview && m_preview->isRendering())) { return; }
    m_origin = pane;
    if (m_revision != m_editor->document()->revision()
        || (pane == Pane::Preview && !m_bound)) { return; }
    selectSection(pane == Pane::Editor ? m_editor->topSourcePosition()
                                      : sourcePosition(m_preview->verticalScrollBar()->value()));
    if (m_sync->isChecked() && current()) { m_scrollTimer.start(); }
}

void DocumentNavigation::synchronize()
{
    if (m_guard || !m_sync->isChecked() || !current()) { return; }
    const QScopedValueRollback<bool> guard(m_guard, true);
    auto* from = m_origin == Pane::Editor ? m_editor->verticalScrollBar() : m_preview->verticalScrollBar();
    auto* to = m_origin == Pane::Editor ? m_preview->verticalScrollBar() : m_editor->verticalScrollBar();
    if (from->value() == 0) { to->setValue(0); }
    else if (from->maximum() > 0 && from->value() == from->maximum()) { to->setValue(to->maximum()); }
    else if (m_origin == Pane::Editor) {
        to->setValue(qRound(previewY(m_editor->topSourcePosition())));
    } else {
        m_editor->scrollToSourcePosition(sourcePosition(from->value()));
    }
}
