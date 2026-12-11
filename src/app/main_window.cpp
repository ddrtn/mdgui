#include "main_window.h"
#include "dependency_dialog.h"
#include "tool_paths_dialog.h"
#include "diagnostics/pandoc_checks.h"
#include "diagnostics/mermaid_checks.h"
#include "diagnostics/pdf_checks.h"
#include "preview/mermaid_renderer.h"
#include "mdgui_build_id.h"
#include "action_icons.h"
#include "export_page_widget.h"
#include "export_profile_widget.h"
#include "export_paragraph_widget.h"
#include "export_diagram_widget.h"
#include "export_odt_text_widget.h"
#include "export_html_text_widget.h"
#include "export_epub_text_widget.h"
#include "font_family_picker.h"
#include "print_dialog.h"
#include <QScopedValueRollback>
#include "interface_theme.h"
#include "recovery_dialog.h"
#include "save_as_dialog.h"
#include "document_changes_bar.h"
#include "document_navigation.h"
#include "workspace_actions.h"
#include "project_search_dialog.h"
#include "document/text_search.h"

#include "document/document_session.h"
#include "document/document_manager.h"
#include "document/document_file_monitor.h"
#include "document/document_recovery.h"
#include "document/document_images.h"
#include "document/document_statistics.h"
#include "editor/markdown_editor.h"
#include "export/export_service.h"
#include "preview/markdown_preview.h"
#include "workspace/workspace_controller.h"
#include "workspace/workspace_model.h"
#include "workspace/attachment_check.h"

#include <QAction>
#include <QActionGroup>
#include <QCheckBox>
#include <QShortcut>
#include <QApplication>
#include <QCloseEvent>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QImageReader>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressDialog>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStandardPaths>
#include <QStyle>
#include <QTabWidget>
#include <QTabBar>
#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>
#include <QToolBar>
#include <QTreeView>
#include <QVBoxLayout>
#include <memory>

MainWindow::MainWindow(QSettings& settings, QWidget* parent)
    : QMainWindow(parent), m_settings(settings),
      m_documents(new DocumentManager(settings.format() == QSettings::IniFormat
          ? QFileInfo(settings.fileName()).absolutePath() + QStringLiteral("/recovery")
          : QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                + QStringLiteral("/recovery"), this)),
      m_session(m_documents->active()->session), m_recovery(m_documents->active()->recovery),
      m_editor(new MarkdownEditor(this)), m_preview(new MarkdownPreview(this)),
      m_documentSplitter(new QSplitter(Qt::Horizontal, this)), m_tree(new QTreeView(this)),
      m_workspace(new WorkspaceController(this, settings.format() == QSettings::IniFormat
          ? QFileInfo(settings.fileName()).absolutePath() + QStringLiteral("/workspaces") : QString())),
      m_export(new ExportService(this)),
      m_previewTimer(new QTimer(this)), m_statisticsTimer(new QTimer(this)),
      m_statisticsLabel(new QLabel(this)), m_positionLabel(new QLabel(this)),
      m_encodingLabel(new QLabel(this)), m_searchBar(new QWidget(this)),
      m_searchInput(new QLineEdit(this)), m_tabs(new QTabBar(this))
{
    setObjectName(QStringLiteral("mainWindow"));
    const auto tools = ToolPaths::read(m_settings);
    m_export->setPrograms(tools.resolvedPandoc(), tools.resolvedPdfEngine(), tools.mermaid);
    m_preview->setMermaidProgram(tools.mermaid);
    InterfaceTheme::instance()->setTheme(InterfaceTheme::fromId(
        m_settings.value(QStringLiteral("interface/theme"), QStringLiteral("system")).toString()));
    resize(1000, 650);
    m_editor->attachDocument(m_session->document());
    m_documentSplitter->setObjectName(QStringLiteral("documentSplitter"));
    m_documentSplitter->setChildrenCollapsible(false);
    m_documentSplitter->addWidget(m_editor);
    m_documentSplitter->addWidget(m_preview);
    m_documentSplitter->setSizes({500, 500});

    auto* central = new QWidget(this);
    auto* centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    m_tabs->setObjectName(QStringLiteral("documentTabs"));
    m_tabs->setDocumentMode(true); m_tabs->setTabsClosable(true);
    m_tabs->setExpanding(false); m_tabs->setUsesScrollButtons(true);
    m_tabs->setElideMode(Qt::ElideMiddle);
    centralLayout->addWidget(m_tabs);
    m_changes = new DocumentChangesBar(m_session, m_recovery, m_editor, central, m_documents->active()->monitor);
    centralLayout->addWidget(m_changes);
    connect(m_changes, &DocumentChangesBar::notification, this,
            [this](const QString& text) { statusBar()->showMessage(text, 15000); });
    centralLayout->addWidget(m_documentSplitter, 1);
    m_searchBar->setObjectName(QStringLiteral("searchBar"));
    auto* searchPanel = new QVBoxLayout(m_searchBar);
    auto* searchLayout = new QHBoxLayout;
    searchPanel->addLayout(searchLayout);
    searchLayout->addWidget(new QLabel(tr("Найти:"), m_searchBar));
    m_searchInput->setObjectName(QStringLiteral("searchInput"));
    m_searchInput->setClearButtonEnabled(true);
    searchLayout->addWidget(m_searchInput, 1);
    auto* previous = new QPushButton(tr("Назад"), m_searchBar);
    auto* next = new QPushButton(tr("Далее"), m_searchBar);
    auto* closeSearch = new QPushButton(tr("Закрыть"), m_searchBar);
    searchLayout->addWidget(previous);
    searchLayout->addWidget(next);
    searchLayout->addWidget(closeSearch);
    auto* options = new QHBoxLayout;
    m_searchCase = new QCheckBox(tr("Учитывать регистр"), m_searchBar);
    m_searchCase->setObjectName(QStringLiteral("searchCaseSensitive"));
    m_searchWords = new QCheckBox(tr("Только целые слова"), m_searchBar);
    m_searchWords->setObjectName(QStringLiteral("searchWholeWords"));
    options->addWidget(m_searchCase); options->addWidget(m_searchWords); options->addStretch();
    searchPanel->addLayout(options);
    m_replaceRow = new QWidget(m_searchBar);
    auto* replaceLayout = new QHBoxLayout(m_replaceRow);
    replaceLayout->setContentsMargins(0, 0, 0, 0);
    replaceLayout->addWidget(new QLabel(tr("Заменить на:"), m_replaceRow));
    m_replaceInput = new QLineEdit(m_replaceRow);
    m_replaceInput->setObjectName(QStringLiteral("replaceInput"));
    m_replaceInput->setClearButtonEnabled(true);
    replaceLayout->addWidget(m_replaceInput, 1);
    auto* replace = new QPushButton(tr("Заменить и далее"), m_replaceRow);
    replace->setObjectName(QStringLiteral("replaceNextButton"));
    replace->setToolTip(tr("Заменить выделенное совпадение или ближайшее следующее в исходном Markdown"));
    auto* replaceEverywhere = new QPushButton(tr("Заменить всё"), m_replaceRow);
    replaceEverywhere->setObjectName(QStringLiteral("replaceAllButton"));
    replaceLayout->addWidget(replace); replaceLayout->addWidget(replaceEverywhere);
    searchPanel->addWidget(m_replaceRow); m_replaceRow->hide();
    connect(replace, &QPushButton::clicked, this, &MainWindow::replaceNext);
    connect(replaceEverywhere, &QPushButton::clicked, this, &MainWindow::replaceAll);
    connect(m_replaceInput, &QLineEdit::returnPressed, this, &MainWindow::replaceNext);
    centralLayout->addWidget(m_searchBar);
    m_searchBar->hide();
    setCentralWidget(central);

    auto* dock = new QDockWidget(tr("Документы"), this);
    dock->setObjectName(QStringLiteral("workspaceDock"));
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    m_tree->setObjectName(QStringLiteral("workspaceTree"));
    m_tree->setAccessibleName(tr("Дерево документов"));
    m_tree->setHeaderHidden(true);
    m_tree->setModel(m_workspace->model());
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setDragDropMode(QAbstractItemView::InternalMove);
    m_tree->setDefaultDropAction(Qt::MoveAction);
    m_tree->setDropIndicatorShown(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setContextMenuPolicy(Qt::ActionsContextMenu);
    m_tree->setSortingEnabled(false);
    auto* workspacePanel = new QWidget(dock);
    auto* workspaceLayout = new QVBoxLayout(workspacePanel);
    workspaceLayout->setContentsMargins(0, 0, 0, 0);
    auto* workspaceTools = new QToolBar(tr("Дерево документов"), workspacePanel);
    workspaceTools->setObjectName(QStringLiteral("workspaceTools"));
    workspaceTools->setToolButtonStyle(Qt::ToolButtonIconOnly);
    workspaceLayout->addWidget(workspaceTools);
    workspaceLayout->addWidget(m_tree);
    dock->setWidget(workspacePanel);
    addDockWidget(Qt::LeftDockWidgetArea, dock);
    connect(m_tree, &QTreeView::clicked, this, &MainWindow::activateTreeDocument);
    connect(m_tree, &QTreeView::activated, this, &MainWindow::activateTreeDocument);
    connect(m_tree, &QTreeView::expanded, this, [this](const QModelIndex& index) {
        if (!m_restoringTree) {
            m_workspace->setExpanded(m_workspace->model()->relativePath(index), true);
        }
    });
    connect(m_tree, &QTreeView::collapsed, this, [this](const QModelIndex& index) {
        if (!m_restoringTree) {
            m_workspace->setExpanded(m_workspace->model()->relativePath(index), false);
        }
    });
    connect(m_tree->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& current) {
                if (!m_restoringTree) {
                    m_workspace->setSelected(m_workspace->model()->relativePath(current));
                }
                const bool valid = current.isValid();
                if (m_moveUpAction) {
                    m_moveUpAction->setEnabled(valid && current.row() > 0);
                    m_moveDownAction->setEnabled(valid && current.row() + 1
                        < m_workspace->model()->rowCount(current.parent()));
                }
            });
    connect(m_workspace, &WorkspaceController::treeAboutToChange, this,
            [this] { m_restoringTree = true; });
    connect(m_workspace, &WorkspaceController::treeChanged, this, &MainWindow::restoreTreeState);
    connect(m_workspace->model(), &QAbstractItemModel::rowsMoved, this, [this] {
        const auto current = m_tree->currentIndex();
        if (m_moveUpAction) {
            m_moveUpAction->setEnabled(current.isValid() && current.row() > 0);
            m_moveDownAction->setEnabled(current.isValid() && current.row() + 1
                < m_workspace->model()->rowCount(current.parent()));
        }
    });
    connect(m_workspace, &WorkspaceController::warning, this,
            [this](const QString& text) { statusBar()->showMessage(text, 15000); });
    connect(m_workspace, &WorkspaceController::activeDocumentRenamed, this,
            [this](const QString& previousPath, const QString& path) {
                if (m_session->filePath() == previousPath && !m_session->relocateFile(path)) {
                    statusBar()->showMessage(tr("Файл переименован и изменён извне; текст сохранён в редакторе."), 15000);
                }
            });

    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(250);
    connect(m_previewTimer, &QTimer::timeout, this, &MainWindow::updatePreview);
    m_statisticsTimer->setSingleShot(true);
    m_statisticsTimer->setInterval(200);
    connect(m_statisticsTimer, &QTimer::timeout, this, &MainWindow::updateDocumentStatistics);
    connect(m_editor, &QPlainTextEdit::textChanged, this, &MainWindow::documentChanged);
    connect(m_editor, &QPlainTextEdit::cursorPositionChanged, this, &MainWindow::updateStatus);
    connect(m_editor, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        m_recovery->setCursorPosition(m_editor->textCursor().position());
        if (m_restorePreviewView && !m_switchingDocument) { rememberView(m_documents->active()); }
    });
    for (auto* bar : {m_editor->verticalScrollBar(), m_editor->horizontalScrollBar()}) {
        connect(bar, &QScrollBar::valueChanged, this, [this] {
            if (m_restorePreviewView && !m_switchingDocument && m_preview->isRendering()) {
                rememberView(m_documents->active());
            }
        });
    }
    connect(m_documents, &DocumentManager::warning, this,
            [this](const QString& message) { statusBar()->showMessage(message, 15000); });
    connect(m_documents, &DocumentManager::documentsChanged, this, [this] { updateTabs(); updateStatus(); });
    connect(m_documents, &DocumentManager::activePathChanged, this, [this] {
        m_previewDirty = true;
        m_preview->invalidate();
        m_preview->verticalScrollBar()->setValue(0);
        updatePreview();
        updateStatus();
        updateDocumentStatistics();
        m_workspace->setActiveDocument(m_session->filePath());
        selectActiveDocument();
    });
    connect(m_preview, &MarkdownPreview::markdownLinkRequested, this,
            [this](const QString& path, const QString& fragment) {
                QString error;
                if (!openDocument(path, &error)) {
                    QMessageBox::warning(this, tr("Открытие документа"), error);
                } else if (!fragment.isEmpty()) {
                    m_preview->navigateToAnchor(fragment);
                }
            });
    connect(m_preview, &MarkdownPreview::externalLinkRequested, this, [this](const QUrl& url) {
        if (!QDesktopServices::openUrl(url)) {
            statusBar()->showMessage(tr("Не удалось открыть ссылку: %1").arg(url.toString()), 5000);
        }
    });
    connect(m_searchInput, &QLineEdit::returnPressed, this, [this] { findText(); });
    connect(next, &QPushButton::clicked, this, [this] { findText(); });
    connect(previous, &QPushButton::clicked, this, [this] { findText(true); });
    const auto closeFind = [this] {
        m_searchBar->hide();
        (m_mode == DisplayMode::Preview ? static_cast<QWidget*>(m_preview)
                                       : static_cast<QWidget*>(m_editor))->setFocus();
    };
    connect(closeSearch, &QPushButton::clicked, this, closeFind);
    auto* closeFindShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), m_searchBar);
    closeFindShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(closeFindShortcut, &QShortcut::activated, this, closeFind);
    m_statisticsLabel->setObjectName(QStringLiteral("documentStatistics"));
    m_statisticsLabel->setAccessibleName(tr("Статистика документа"));
    m_statisticsLabel->setToolTip(tr("Статистика исходного Markdown, включая разметку. "
        "Слова — группы букв и цифр; символы — кодовые точки Unicode, "
        "включая пробелы и переводы строк. Пустой документ содержит одну строку."));
    statusBar()->addPermanentWidget(m_statisticsLabel);
    statusBar()->addPermanentWidget(m_positionLabel);
    statusBar()->addPermanentWidget(m_encodingLabel);
    auto* previewStatus = new QLabel(tr("Превью: обновление…"), this);
    previewStatus->setObjectName(QStringLiteral("previewStatus"));
    previewStatus->hide();
    statusBar()->addPermanentWidget(previewStatus);
    connect(m_preview, &MarkdownPreview::renderingChanged, previewStatus, &QWidget::setVisible);
    createActions();
    connect(m_export, &ExportService::started, this, [this] {
        if (!m_export->isBusy()) {
            return;
        }
        m_exportAction->setEnabled(false);
        m_printAction->setEnabled(false); m_printPreviewAction->setEnabled(false);
        // No idle dialog means no deferred QProgressDialog force-show timer.
        m_exportProgress = new QProgressDialog(tr("Экспорт документа…"), tr("Отмена"), 0, 0, this);
        m_exportProgress->setObjectName(QStringLiteral("exportProgress"));
        m_exportProgress->setWindowTitle(tr("Экспорт"));
        m_exportProgress->setWindowModality(Qt::NonModal);
        m_exportProgress->setMinimumDuration(0);
        connect(m_exportProgress, &QProgressDialog::canceled, m_export, &ExportService::cancel);
        m_exportProgress->show();
    });
    connect(m_export, &ExportService::progress, this, [this](const QString& stage) {
        if (m_exportProgress && m_export->isBusy()) {
            m_exportProgress->setLabelText(stage);
        }
    });
    connect(m_export, &ExportService::finished, this, [this](bool success, const QString& message) {
        if (m_exportProgress) {
            m_exportProgress->reset();
            m_exportProgress->hide();
            m_exportProgress->deleteLater();
            m_exportProgress = nullptr;
        }
        m_exportAction->setEnabled(true);
        m_printAction->setEnabled(true); m_printPreviewAction->setEnabled(true);
        if (!success && !m_export->wasCancelled()) {
            QMessageBox warning(QMessageBox::Warning, tr("Ошибка экспорта"),
                tr("Не удалось завершить экспорт. Подробности приведены в журнале."),
                QMessageBox::Ok, this);
            warning.setTextFormat(Qt::PlainText);
            warning.setDetailedText(message);
            warning.exec();
        } else if (success && !m_export->warnings().isEmpty()) {
            QMessageBox warning(QMessageBox::Warning, tr("Экспорт с предупреждениями"),
                tr("Файл создан с замечаниями. "
                   "Откройте подробности перед использованием результата."), QMessageBox::Ok, this);
            warning.setObjectName(QStringLiteral("exportWarnings"));
            warning.setTextFormat(Qt::PlainText);
            warning.setDetailedText(m_export->warnings().join(QLatin1Char('\n')));
            warning.exec();
            statusBar()->showMessage(tr("Экспорт завершён с предупреждениями."), 15000);
        } else {
            statusBar()->showMessage(message, 15000);
        }
        if (m_closeAfterExport) {
            m_closeAfterExport = false;
            QTimer::singleShot(0, this, [this] { close(); });
        }
    });
    workspaceTools->addAction(m_moveUpAction);
    workspaceTools->addAction(m_moveDownAction);
    auto* refreshTree = workspaceTools->addAction(tr("Обновить"));
    refreshTree->setObjectName(QStringLiteral("refreshWorkspace"));
    refreshTree->setShortcut(QKeySequence(QStringLiteral("F5")));
    setActionIcon(refreshTree, QStringLiteral("refresh"));
    refreshTree->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_tree->addAction(refreshTree);
    connect(refreshTree, &QAction::triggered, m_workspace, &WorkspaceController::refresh);
    menuBar()->findChild<QMenu*>(QStringLiteral("viewMenu"))->addSeparator();
    menuBar()->findChild<QMenu*>(QStringLiteral("viewMenu"))->addAction(dock->toggleViewAction());
    setActionIcon(dock->toggleViewAction(), QStringLiteral("sidebar"));
    m_navigation = new DocumentNavigation(this, m_editor, m_preview, m_settings);
    auto* navigation = m_navigation;
    tabifyDockWidget(dock, navigation->dock());
    dock->raise();
    auto* viewMenu = menuBar()->findChild<QMenu*>(QStringLiteral("viewMenu"));
    viewMenu->addAction(navigation->dock()->toggleViewAction());
    setActionIcon(navigation->dock()->toggleViewAction(), QStringLiteral("sidebar"));
    viewMenu->addAction(navigation->syncAction());
    setActionIcon(navigation->syncAction(), QStringLiteral("split"));
    auto* projectActions = new WorkspaceActions(this, m_tree, m_workspace, m_session,
        (settings.format() == QSettings::IniFormat ? QFileInfo(settings.fileName()).absolutePath()
            : QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)) + "/link-transactions", m_documents);
    connect(projectActions, &WorkspaceActions::sourceRequested, this, &MainWindow::locateSource);
    connect(m_documents, &DocumentManager::aboutToActivate, this,
        [this](OpenDocument* outgoing, OpenDocument*) { rememberView(outgoing); });
    connect(m_documents, &DocumentManager::activeChanged, this, &MainWindow::activateDocument);
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int index) {
        if (index >= 0 && index < m_documents->documents().size()) { m_documents->activate(m_documents->documents()[index]); }
    });
    connect(m_tabs, &QTabBar::tabCloseRequested, this, &MainWindow::closeTab);
    connect(m_preview, &MarkdownPreview::rendered, this, [this] {
        if (!m_restorePreviewView || m_preview->displayedSource() != m_session->sourceText()) { return; }
        const auto view = m_documents->active()->view;
        const QSignalBlocker editorVertical(m_editor->verticalScrollBar());
        const QSignalBlocker editorHorizontal(m_editor->horizontalScrollBar());
        const QSignalBlocker previewVertical(m_preview->verticalScrollBar());
        const QSignalBlocker previewHorizontal(m_preview->horizontalScrollBar());
        auto cursor = m_preview->textCursor();
        const int last = m_preview->document()->characterCount() - 1;
        cursor.setPosition(qBound(0, view.previewAnchor, last));
        cursor.setPosition(qBound(0, view.previewPosition, last), QTextCursor::KeepAnchor);
        m_preview->setTextCursor(cursor);
        m_preview->verticalScrollBar()->setValue(view.previewVertical);
        m_preview->horizontalScrollBar()->setValue(view.previewHorizontal);
        m_editor->verticalScrollBar()->setValue(view.editorVertical);
        m_editor->horizontalScrollBar()->setValue(view.editorHorizontal);
        m_restorePreviewView = false;
    });
    auto* nextTab = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Tab")), this);
    connect(nextTab, &QShortcut::activated, this, [this] {
        m_tabs->setCurrentIndex((m_tabs->currentIndex() + 1) % m_tabs->count());
    });
    auto* previousTab = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Tab")), this);
    connect(previousTab, &QShortcut::activated, this, [this] {
        m_tabs->setCurrentIndex((m_tabs->currentIndex() + m_tabs->count() - 1) % m_tabs->count());
    });
    updateTabs();
    restoreSettings();
    updateStatus();
    updateDocumentStatistics();
}

DocumentSession* MainWindow::session() const { return m_session; }
MarkdownEditor* MainWindow::editor() const { return m_editor; }
MarkdownPreview* MainWindow::preview() const { return m_preview; }
MainWindow::DisplayMode MainWindow::displayMode() const { return m_mode; }
WorkspaceController* MainWindow::workspace() const { return m_workspace; }
ExportService* MainWindow::exportService() const { return m_export; }
DocumentRecovery* MainWindow::recovery() const { return m_recovery; }
DocumentManager* MainWindow::documents() const { return m_documents; }

void MainWindow::updateTabs()
{
    const QSignalBlocker guard(m_tabs);
    while (m_tabs->count() > m_documents->documents().size()) { m_tabs->removeTab(m_tabs->count() - 1); }
    for (int i = 0; i < m_documents->documents().size(); ++i) {
        auto* entry = m_documents->documents()[i];
        const QString path = entry->session->filePath();
        const QString label = (path.isEmpty() ? tr("Без имени %1").arg(entry->number) : QFileInfo(path).fileName())
            + (entry->session->isModified() ? QStringLiteral(" *") : QString());
        if (i == m_tabs->count()) { m_tabs->addTab(label); }
        else { m_tabs->setTabText(i, label); }
        m_tabs->setTabToolTip(i, path.isEmpty() ? label : path);
    }
    m_tabs->setCurrentIndex(static_cast<int>(m_documents->documents().indexOf(m_documents->active())));
}

void MainWindow::rememberView(OpenDocument* entry)
{
    if (!entry || m_switchingDocument) { return; }
    auto& view = entry->view;
    view.position = m_editor->textCursor().position(); view.anchor = m_editor->textCursor().anchor();
    view.editorVertical = m_editor->verticalScrollBar()->value();
    view.editorHorizontal = m_editor->horizontalScrollBar()->value();
    entry->recovery->setCursorPosition(view.position);
    if (!m_restorePreviewView && !m_preview->isRendering() && m_preview->displayedSource() == entry->session->sourceText()) {
        view.previewVertical = m_preview->verticalScrollBar()->value();
        view.previewHorizontal = m_preview->horizontalScrollBar()->value();
        view.previewPosition = m_preview->textCursor().position(); view.previewAnchor = m_preview->textCursor().anchor();
    }
}

void MainWindow::activateDocument()
{
    // These modeless windows are bound to one session. Close before detaching it;
    // background jobs own immutable snapshots and only request cancellation.
    for (const auto& name : {"attachmentCheckDialog", "projectSearchDialog", "linkRewriteDialog",
                            "linkRecoveryDialog", "projectReplaceDialog"}) {
        if (auto* dialog = findChild<QDialog*>(name)) { dialog->setObjectName({}); dialog->close(); }
    }
    m_switchingDocument = true; m_previewTimer->stop(); m_statisticsTimer->stop();
    auto* entry = m_documents->active();
    m_session = entry->session; m_recovery = entry->recovery;
    m_lastEditorSource = m_session->sourceText();
    m_restorePreviewView = false; m_preview->reset();
    {
        const QSignalBlocker guard(m_editor);
        m_editor->attachDocument(m_session->document());
        const int last = m_session->document()->characterCount() - 1;
        auto cursor = m_editor->textCursor();
        cursor.setPosition(qBound(0, entry->view.anchor, last));
        cursor.setPosition(qBound(0, entry->view.position, last), QTextCursor::KeepAnchor);
        m_editor->setTextCursor(cursor);
        m_editor->verticalScrollBar()->setValue(entry->view.editorVertical);
        m_editor->horizontalScrollBar()->setValue(entry->view.editorHorizontal);
    }
    m_changes->bind(m_session, m_recovery, entry->monitor);
    m_navigation->reset();
    m_restorePreviewView = true; m_previewDirty = true; m_switchingDocument = false;
    m_undoAction->setEnabled(m_session->document()->isUndoAvailable());
    m_redoAction->setEnabled(m_session->document()->isRedoAvailable());
    m_workspace->setActiveDocument(m_session->filePath()); selectActiveDocument();
    updateTabs(); updateStatus(); updateDocumentStatistics(); updatePreview();
    (m_mode == DisplayMode::Preview ? static_cast<QWidget*>(m_preview) : static_cast<QWidget*>(m_editor))->setFocus();
}

bool MainWindow::closeTab(int index)
{
    if (index < 0 || index >= m_documents->documents().size()) { return false; }
    m_documents->activate(m_documents->documents()[index]);
    if (!maybeSave()) { return false; }
    QString error;
    if (!m_documents->remove(m_documents->active(), &error)) {
        QMessageBox::warning(this, tr("Закрытие документа"), error); return false;
    }
    return true;
}

bool MainWindow::confirmDocuments(const QList<OpenDocument*>& entries)
{
    auto* original = m_documents->active();
    for (auto* entry : entries) {
        entry->monitor->checkNow();
        if (!entry->session->isModified()) { continue; }
        m_documents->activate(entry);
        if (!maybeSave()) { return false; }
    }
    m_documents->activate(original);
    return true;
}

void MainWindow::showRecoveryDialog(bool startup)
{
    const QString id = chooseRecoveryEntry(*m_recovery, this, startup);
    if (id.isEmpty()) {
        return;
    }
    for (const auto& draft : m_recovery->pendingEntries()) {
        if (draft.id == id && m_documents->find(draft.filePath)) {
            QMessageBox::information(this, tr("Восстановление документа"),
                tr("Этот файл уже открыт. Закройте его вкладку перед восстановлением черновика.")); return;
        }
    }
    auto* previous = m_documents->active();
    auto* restored = m_documents->create();
    QString error;
    int position = 0;
    if (!m_recovery->restore(id, &position, &error)) {
        if (restored != previous) { m_documents->remove(restored); m_documents->activate(previous); }
        QMessageBox::warning(this, tr("Восстановление документа"), error);
        return;
    }
    auto cursor = m_editor->textCursor();
    cursor.setPosition(qBound(0, position, m_session->document()->characterCount() - 1));
    m_editor->setTextCursor(cursor);
    m_editor->ensureCursorVisible();
    m_editor->setFocus();
    statusBar()->showMessage(tr("Черновик восстановлен. Сохраните документ для записи в файл."), 15000);
}

void MainWindow::createActions()
{
    auto* fileMenu = menuBar()->addMenu(tr("&Файл"));
    auto* toolBar = addToolBar(tr("Основная панель"));
    toolBar->setObjectName(QStringLiteral("mainToolBar"));
    toolBar->setMovable(false);
    toolBar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolBar->setIconSize(QSize(24, 24));
    const auto addAction = [this](QMenu* menu, const QString& text, const QKeySequence& shortcut,
                                 auto callback) {
        auto* action = menu->addAction(text);
        action->setShortcut(shortcut);
        connect(action, &QAction::triggered, this, callback);
        return action;
    };
    auto* create = addAction(fileMenu, tr("&Новый"), QKeySequence::New, [this] { newDocument(); });
    create->setObjectName(QStringLiteral("newDocumentAction")); toolBar->addAction(create);
    toolBar->addAction(addAction(fileMenu, tr("&Открыть…"), QKeySequence::Open,
                                [this] { chooseDocument(); }));
    auto* openDirectory = addAction(fileMenu, tr("Открыть каталог…"),
                                    QKeySequence(QStringLiteral("Ctrl+Shift+O")),
                                    [this] { chooseWorkspace(); });
    openDirectory->setObjectName(QStringLiteral("openWorkspaceAction"));
    toolBar->addAction(openDirectory);
    toolBar->addAction(addAction(fileMenu, tr("&Сохранить"), QKeySequence::Save,
                                [this] { saveDocument(); }));
    auto* saveAs = addAction(fileMenu, tr("Сохранить &как…"), QKeySequence::SaveAs,
                             [this] { saveDocument(true); });
    saveAs->setObjectName(QStringLiteral("saveAsAction"));
    m_exportAction = addAction(fileMenu, tr("Экспорт…"), QKeySequence(QStringLiteral("Ctrl+E")),
                               [this] { chooseExport(); });
    m_exportAction->setObjectName(QStringLiteral("exportAction"));
    toolBar->addAction(m_exportAction);
    fileMenu->addSeparator();
    addAction(fileMenu, tr("&Выход"), QKeySequence::Quit, [this] { close(); });

    auto* editMenu = menuBar()->addMenu(tr("&Правка"));
    m_undoAction = addAction(editMenu, tr("&Отменить"), QKeySequence::Undo,
                             [this] { m_editor->undo(); });
    m_redoAction = addAction(editMenu, tr("&Повторить"), QKeySequence::Redo,
                             [this] { m_editor->redo(); });
    m_undoAction->setEnabled(false);
    m_redoAction->setEnabled(false);
    connect(m_editor, &QPlainTextEdit::undoAvailable, m_undoAction, &QAction::setEnabled);
    connect(m_editor, &QPlainTextEdit::redoAvailable, m_redoAction, &QAction::setEnabled);
    toolBar->addSeparator();
    toolBar->addAction(m_undoAction);
    toolBar->addAction(m_redoAction);
    editMenu->addSeparator();
    toolBar->addAction(addAction(editMenu, tr("Найти…"), QKeySequence::Find,
        [this] { m_replaceRow->hide(); showSearch(); }));
    addAction(editMenu, tr("Найти далее"), QKeySequence::FindNext, [this] { findText(); });
    addAction(editMenu, tr("Найти назад"), QKeySequence::FindPrevious,
              [this] { findText(true); });
    addAction(editMenu, tr("Перейти к строке…"), QKeySequence(QStringLiteral("Ctrl+G")),
              [this] { goToLine(); });
    editMenu->addSeparator();
    m_moveUpAction = editMenu->addAction(tr("Выше в дереве"));
    m_moveDownAction = editMenu->addAction(tr("Ниже в дереве"));
    m_moveUpAction->setObjectName(QStringLiteral("moveTreeUp"));
    m_moveDownAction->setObjectName(QStringLiteral("moveTreeDown"));
    m_moveUpAction->setShortcut(QKeySequence(QStringLiteral("Alt+Up")));
    m_moveDownAction->setShortcut(QKeySequence(QStringLiteral("Alt+Down")));
    for (auto* action : {m_moveUpAction, m_moveDownAction}) {
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        action->setEnabled(false);
        m_tree->addAction(action);
    }
    const auto moveTree = [this](int direction) {
        const QPersistentModelIndex current(m_tree->currentIndex());
        if (m_workspace->model()->moveSibling(current, direction)) {
            m_tree->setCurrentIndex(current);
            // The selected index stays persistent, so currentChanged may not be emitted.
            m_moveUpAction->setEnabled(current.row() > 0);
            m_moveDownAction->setEnabled(current.row() + 1
                < m_workspace->model()->rowCount(current.parent()));
        }
    };
    connect(m_moveUpAction, &QAction::triggered, this, [moveTree] { moveTree(-1); });
    connect(m_moveDownAction, &QAction::triggered, this, [moveTree] { moveTree(1); });

    auto* viewMenu = menuBar()->addMenu(tr("&Вид"));
    viewMenu->setObjectName(QStringLiteral("viewMenu"));
    auto* modeGroup = new QActionGroup(this);
    modeGroup->setExclusive(true);
    const QString labels[] = {tr("Редактор"), tr("Превью"), tr("Редактор и превью")};
    toolBar->addSeparator();
    for (int i = 0; i < 3; ++i) {
        auto* action = viewMenu->addAction(labels[i]);
        action->setObjectName(QStringLiteral("modeAction%1").arg(i));
        action->setCheckable(true);
        action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+%1").arg(i + 1)));
        modeGroup->addAction(action);
        toolBar->addAction(action);
        m_modeActions[i] = action;
        connect(action, &QAction::triggered, this,
                [this, i] { setDisplayMode(static_cast<DisplayMode>(i)); });
    }
    m_swapPanelsAction = viewMenu->addAction(tr("Превью слева"));
    m_swapPanelsAction->setObjectName(QStringLiteral("swapPanelsAction"));
    m_swapPanelsAction->setCheckable(true);
    m_swapPanelsAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+4")));
    m_swapPanelsAction->setStatusTip(tr("Поменять редактор и превью местами в двухпанельном режиме"));
    toolBar->addAction(m_swapPanelsAction);
    connect(m_swapPanelsAction, &QAction::toggled, this, &MainWindow::setPreviewOnLeft);
    auto* wrapAction = viewMenu->addAction(tr("Перенос длинных строк"));
    wrapAction->setCheckable(true);
    wrapAction->setChecked(m_settings.value(QStringLiteral("editor/wordWrap"), true).toBool());
    m_editor->setLineWrapMode(wrapAction->isChecked() ? QPlainTextEdit::WidgetWidth
                                                    : QPlainTextEdit::NoWrap);
    connect(wrapAction, &QAction::toggled, this, [this](bool enabled) {
        m_editor->setLineWrapMode(enabled ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    });
    const auto decorate = [](QMenu* menu, const QStringList& names) {
        int index = 0;
        for (auto* action : menu->actions()) {
            if (!action->isSeparator()) {
                setActionIcon(action, names.at(index++));
            }
        }
    };
    decorate(fileMenu, {"new", "open", "folder", "save", "save-as", "export", "quit"});
    decorate(editMenu, {"undo", "redo", "search", "next", "previous", "line", "up", "down"});
    decorate(viewMenu, {"editor", "preview", "split", "swap-panels", "wrap"});
    editMenu->addSeparator();
    auto* replace = addAction(editMenu, tr("Заменить в документе…"), QKeySequence::Replace, [this] { showReplace(); });
    replace->setObjectName(QStringLiteral("replaceAction")); setActionIcon(replace, QStringLiteral("editor"));
    m_projectSearchAction = addAction(editMenu, tr("Найти в проекте…"), QKeySequence(QStringLiteral("Ctrl+Shift+F")),
                                     [this] { showProjectSearch(); });
    m_projectSearchAction->setObjectName(QStringLiteral("projectSearchAction"));
    setActionIcon(m_projectSearchAction, QStringLiteral("search"));
    m_projectSearchAction->setEnabled(!m_workspace->rootPath().isEmpty());
    connect(m_workspace, &WorkspaceController::treeChanged, this,
        [this] { m_projectSearchAction->setEnabled(!m_workspace->rootPath().isEmpty()); });
    createThemeMenu(viewMenu);
    auto* quit = fileMenu->actions().last();
    m_printAction = new QAction(tr("Печать…"), this);
    m_printAction->setObjectName(QStringLiteral("printAction"));
    m_printAction->setShortcut(QKeySequence::Print);
    setActionIcon(m_printAction, QStringLiteral("print"));
    fileMenu->insertAction(quit, m_printAction);
    connect(m_printAction, &QAction::triggered, this, [this] { printDocument(false); });
    m_printPreviewAction = new QAction(tr("Предварительный просмотр печати…"), this);
    m_printPreviewAction->setObjectName(QStringLiteral("printPreviewAction"));
    setActionIcon(m_printPreviewAction, QStringLiteral("preview"));
    fileMenu->insertAction(quit, m_printPreviewAction);
    connect(m_printPreviewAction, &QAction::triggered, this, [this] { printDocument(true); });
    fileMenu->insertSeparator(quit);
    createDocumentActions(fileMenu);
    createFormattingActions();
    createImageActions();
    auto* helpMenu = menuBar()->addMenu(tr("&Помощь"));
    helpMenu->setObjectName(QStringLiteral("helpMenu"));
    auto* diagnostics = helpMenu->addAction(tr("Диагностика зависимостей…"));
    diagnostics->setObjectName("dependencyDiagnosticsAction");
    setActionIcon(diagnostics, QStringLiteral("search"));
    connect(diagnostics, &QAction::triggered, this, [this] {
        if (auto* existing = findChild<DependencyDialog*>("dependencyDialog")) {
            existing->show(); existing->raise(); existing->activateWindow(); return;
        }
        const auto availability = [this] { return tr("По наличию исполняемых файлов:\nHTML / ODT / EPUB / FB2: %1\nPDF: %2")
            .arg(m_export->isAvailable(ExportService::Format::Html) ? tr("найдены") : tr("не найдены"),
                 m_export->isAvailable(ExportService::Format::Pdf) ? tr("найдены") : tr("не найдены")); };
        const auto specs = [this] { const auto tools = ToolPaths::read(m_settings); auto list = QList<ToolSpec>{
            {"Pandoc", m_export->pandocProgram()}, {tr("PDF — выбранный движок"), m_export->pdfEngine()},
            {"Mermaid (mmdr)", tools.mermaid.isEmpty() ? MermaidRenderer::findProgram() : tools.mermaid},
            {"XeLaTeX", QStandardPaths::findExecutable("xelatex")},
            {"Typst", QStandardPaths::findExecutable("typst")}};
            list.append(PandocChecks::requests(m_export->pandocProgram()));
            list.append(MermaidChecks::request(tools.mermaid.isEmpty() ? MermaidRenderer::findProgram() : tools.mermaid));
            list.append(PdfChecks::request(m_export->pdfEngine()));
            list.append(PdfChecks::pipelineRequest(m_export->pandocProgram(), m_export->pdfEngine()));
            return list; };
        auto* dialog = new DependencyDialog(specs(), availability(), this);
        connect(dialog, &DependencyDialog::pathsRequested, this, [this, dialog, specs, availability] {
            const bool saved = editToolPaths(ToolPaths::read(m_settings), [this](const ToolPaths& paths) {
                if (m_export->isBusy() || m_printing) { return tr("Дождитесь завершения экспорта или печати."); }
                if (!paths.save(m_settings)) { return tr("Не удалось сохранить настройки программ."); }
                m_export->setPrograms(paths.resolvedPandoc(), paths.resolvedPdfEngine(), paths.mermaid);
                m_preview->setMermaidProgram(paths.mermaid);
                m_previewDirty = true;
                updatePreview();
                return QString();
            }, dialog);
            if (saved) { dialog->restart(specs(), availability()); }
        });
        dialog->show();
    });
    auto* about = helpMenu->addAction(tr("О программе…"));
    about->setObjectName(QStringLiteral("aboutAction"));
    about->setMenuRole(QAction::AboutRole);
    about->setIcon(style()->standardIcon(QStyle::SP_MessageBoxInformation));
    connect(about, &QAction::triggered, this, &MainWindow::showAbout);
}

void MainWindow::showAbout()
{
    if (auto* existing = findChild<QMessageBox*>(QStringLiteral("aboutDialog"))) {
        existing->raise();
        existing->activateWindow();
        return;
    }
    auto* dialog = new QMessageBox(QMessageBox::Information, tr("О программе"),
        tr("<h3>MDGUI</h3><p>Версия приложения: <b>%1</b></p>"
           "<p>Markdown-редактор на Qt Widgets без веб-движка.</p>"
           "<p>Редактирование и превью, рабочие каталоги с ручным порядком документов, "
           "экспорт в PDF, ODT, HTML, EPUB и FB2 через внешние инструменты.</p>"
           "<p>Версия Qt: %2</p><p>Сборка: <code>%3</code></p>"
           "<p><a href=\"https://gitflic.ru/project/egbobryshev/mdgui\">"
           "Репозиторий проекта</a></p>")
            .arg(QCoreApplication::applicationVersion().toHtmlEscaped(),
                 QString::fromLatin1(qVersion()).toHtmlEscaped(),
                 QStringLiteral(MDGUI_BUILD_ID).toHtmlEscaped()), QMessageBox::Ok, this);
    dialog->setObjectName(QStringLiteral("aboutDialog"));
    dialog->setTextFormat(Qt::RichText);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void MainWindow::createThemeMenu(QMenu* viewMenu)
{
    auto* menu = viewMenu->addMenu(tr("Тема"));
    menu->setObjectName(QStringLiteral("themeMenu"));
    setActionIcon(menu->menuAction(), QStringLiteral("theme"));
    auto* group = new QActionGroup(menu);
    group->setExclusive(true);
    using Theme = InterfaceTheme::Theme;
    const QString labels[] = {tr("Системная"), tr("Светлая"), tr("Тёмная"),
                              tr("Вырвиглазно-кислотная (just for lulz)")};
    const Theme themes[] = {Theme::System, Theme::Light, Theme::Dark, Theme::Acid};
    auto* controller = InterfaceTheme::instance();
    for (int i = 0; i < 4; ++i) {
        const Theme theme = themes[i];
        auto* action = menu->addAction(labels[i]);
        action->setObjectName(QStringLiteral("themeAction_%1").arg(InterfaceTheme::id(theme)));
        setActionIcon(action, QStringLiteral("theme-%1").arg(InterfaceTheme::id(theme)));
        action->setCheckable(true);
        action->setChecked(controller->theme() == theme);
        group->addAction(action);
        connect(action, &QAction::triggered, this, [this, controller, theme] {
            controller->setTheme(theme);
            m_settings.setValue(QStringLiteral("interface/theme"), InterfaceTheme::id(theme));
            m_settings.sync();
        });
        connect(controller, &InterfaceTheme::themeChanged, action, [action, theme](Theme current) {
            action->setChecked(current == theme);
        });
    }
}

void MainWindow::createDocumentActions(QMenu* fileMenu)
{
    auto* quit = fileMenu->actions().last();
    m_closeDocumentAction = new QAction(tr("Закрыть файл"), this);
    m_closeDocumentAction->setObjectName(QStringLiteral("closeDocumentAction"));
    m_closeDocumentAction->setShortcut(QKeySequence::Close);
    setActionIcon(m_closeDocumentAction, QStringLiteral("close-file"));
    fileMenu->insertAction(quit, m_closeDocumentAction);
    connect(m_closeDocumentAction, &QAction::triggered, this, [this] { closeDocument(); });
    m_closeWorkspaceAction = new QAction(tr("Закрыть каталог"), this);
    m_closeWorkspaceAction->setObjectName(QStringLiteral("closeWorkspaceAction"));
    setActionIcon(m_closeWorkspaceAction, QStringLiteral("close-folder"));
    fileMenu->insertAction(quit, m_closeWorkspaceAction);
    connect(m_closeWorkspaceAction, &QAction::triggered, this, [this] {
        QString error;
        if (!closeWorkspace(&error) && !error.isEmpty()) {
            QMessageBox::warning(this, tr("Закрытие каталога"), error);
        }
    });
    auto* recover = new QAction(tr("Восстановить черновик…"), this);
    recover->setObjectName(QStringLiteral("recoverDocumentAction"));
    setActionIcon(recover, QStringLiteral("recent"));
    fileMenu->insertAction(quit, recover);
    connect(recover, &QAction::triggered, this, [this] { showRecoveryDialog(); });
    m_recentFilesMenu = new QMenu(tr("Последние файлы"), fileMenu);
    m_recentFilesMenu->setObjectName(QStringLiteral("recentFilesMenu"));
    m_recentDirectoriesMenu = new QMenu(tr("Последние каталоги"), fileMenu);
    m_recentDirectoriesMenu->setObjectName(QStringLiteral("recentDirectoriesMenu"));
    fileMenu->insertMenu(quit, m_recentFilesMenu);
    fileMenu->insertMenu(quit, m_recentDirectoriesMenu);
    setActionIcon(m_recentFilesMenu->menuAction(), QStringLiteral("recent"));
    setActionIcon(m_recentDirectoriesMenu->menuAction(), QStringLiteral("recent"));
    fileMenu->insertSeparator(quit);
    rebuildRecentMenu(false);
    rebuildRecentMenu(true);
}

void MainWindow::rememberPath(const QString& path, bool directory)
{
    const QString key = directory ? QStringLiteral("files/recentDirectories")
                                  : QStringLiteral("files/recentFiles");
    const QString canonical = QFileInfo(path).canonicalFilePath();
    if (canonical.isEmpty()) {
        return;
    }
    auto paths = m_settings.value(key).toStringList();
    // Canonicalisation also deduplicates symlink aliases stored by an older session.
    QStringList cleaned{canonical};
    for (const auto& item : paths) {
        if (item.isEmpty() || !QDir::isAbsolutePath(item)) {
            continue;
        }
        const QFileInfo info(item);
        const QString resolved = info.exists() ? info.canonicalFilePath() : info.absoluteFilePath();
        if (!resolved.isEmpty() && !cleaned.contains(resolved) && cleaned.size() < 10) {
            cleaned.append(resolved);
        }
    }
    m_settings.setValue(key, cleaned);
    m_settings.sync();
    rebuildRecentMenu(directory);
}

void MainWindow::rebuildRecentMenu(bool directory)
{
    auto* menu = directory ? m_recentDirectoriesMenu : m_recentFilesMenu;
    const QString key = directory ? QStringLiteral("files/recentDirectories")
                                  : QStringLiteral("files/recentFiles");
    menu->clear();
    const auto paths = m_settings.value(key).toStringList();
    QStringList seen;
    for (const auto& stored : paths) {
        if (stored.isEmpty() || !QDir::isAbsolutePath(stored)) {
            continue;
        }
        const QFileInfo info(stored);
        const QString path = info.exists() ? info.canonicalFilePath() : info.absoluteFilePath();
        if (path.isEmpty() || seen.contains(path)) {
            continue;
        }
        seen.append(path);
        if (seen.size() > 10) {
            break;
        }
        auto* action = menu->addAction(path);
        // File names containing '&' must not become menu mnemonics.
        action->setText(QString(path).replace("&", "&&"));
        action->setData(path);
        setActionIcon(action, directory ? QStringLiteral("folder") : QStringLiteral("open"));
        action->setToolTip(path);
        connect(action, &QAction::triggered, this, [this, path, directory] {
            // Opening changes the menu; defer so the triggering QAction is not
            // deleted while it is delivering its signal.
            QTimer::singleShot(0, this, [this, path, directory] { openRecent(path, directory); });
        });
    }
    if (seen.isEmpty()) {
        auto* empty = menu->addAction(tr("Нет недавних открытий"));
        empty->setEnabled(false);
        setActionIcon(empty, QStringLiteral("recent"));
    }
    menu->addSeparator();
    auto* clear = menu->addAction(tr("Очистить историю"));
    setActionIcon(clear, QStringLiteral("clear-history"));
    clear->setEnabled(!seen.isEmpty());
    connect(clear, &QAction::triggered, this, [this, key, directory] {
        m_settings.remove(key);
        m_settings.sync();
        QTimer::singleShot(0, this, [this, directory] { rebuildRecentMenu(directory); });
    });
}

void MainWindow::openRecent(const QString& path, bool directory)
{
    QString error;
    if (directory) {
        if (openWorkspace(path, &error)) {
            return;
        }
    } else {
        if (openDocument(path, &error)) {
            return;
        }
    }
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Недавние открытия"), error);
    }
}

void MainWindow::createFormattingActions()
{
    using Format = MarkdownEditor::Format;
    m_formatMenu = menuBar()->addMenu(tr("&Markdown"));
    m_formatMenu->setObjectName(QStringLiteral("formatMenu"));
    addToolBarBreak();
    m_formatToolBar = addToolBar(tr("Форматирование Markdown"));
    m_formatToolBar->setObjectName(QStringLiteral("formatToolBar"));
    m_formatToolBar->setMovable(false);
    m_formatToolBar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_formatToolBar->setIconSize(QSize(22, 22));
    const auto add = [this](Format format, const QString& label, const QString& name,
                           const QString& shortcut = {}) {
        auto* action = m_formatMenu->addAction(label);
        action->setObjectName(QStringLiteral("format-%1").arg(name));
        if (!shortcut.isEmpty()) {
            action->setShortcut(QKeySequence(shortcut));
        }
        setActionIcon(action, name);
        m_formatToolBar->addAction(action);
        connect(action, &QAction::triggered, this, [this, format] {
            if (m_mode != DisplayMode::Preview) {
                m_editor->applyFormat(format);
            }
        });
    };
    add(Format::Heading1, tr("Заголовок 1"), "heading1");
    add(Format::Heading2, tr("Заголовок 2"), "heading2");
    add(Format::Heading3, tr("Заголовок 3"), "heading3");
    m_formatToolBar->addSeparator();
    add(Format::Bold, tr("Жирный"), "bold", "Ctrl+B");
    add(Format::Italic, tr("Курсив"), "italic", "Ctrl+I");
    add(Format::Strike, tr("Зачёркнутый"), "strike");
    add(Format::InlineCode, tr("Код в строке"), "inline-code");
    add(Format::CodeBlock, tr("Блок кода"), "code-block");
    m_formatToolBar->addSeparator();
    add(Format::Quote, tr("Цитата"), "quote");
    add(Format::BulletList, tr("Маркированный список"), "bullet-list");
    add(Format::OrderedList, tr("Нумерованный список"), "ordered-list");
    add(Format::TaskList, tr("Список задач"), "task-list");
    add(Format::Link, tr("Ссылка"), "link", "Ctrl+K");
    add(Format::Image, tr("Изображение"), "image");
    add(Format::Table, tr("Таблица"), "table");
    add(Format::Rule, tr("Разделитель"), "rule");
}

void MainWindow::createImageActions()
{
    m_insertMenu = new QMenu(tr("&Вставка"), this);
    m_insertMenu->setObjectName(QStringLiteral("insertMenu"));
    menuBar()->insertMenu(m_formatMenu->menuAction(), m_insertMenu);
    m_insertImageFileAction = m_insertMenu->addAction(tr("Изображение из файла…"));
    m_insertImageFileAction->setObjectName(QStringLiteral("insertImageFileAction"));
    m_insertImageFileAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+I")));
    setActionIcon(m_insertImageFileAction, QStringLiteral("image"));
    connect(m_insertImageFileAction, &QAction::triggered, this, &MainWindow::chooseImage);
    m_insertClipboardImageAction = m_insertMenu->addAction(tr("Изображение из буфера обмена"));
    m_insertClipboardImageAction->setObjectName(QStringLiteral("insertClipboardImageAction"));
    m_insertClipboardImageAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+V")));
    setActionIcon(m_insertClipboardImageAction, QStringLiteral("image"));
    connect(m_insertClipboardImageAction, &QAction::triggered, this, &MainWindow::pasteImage);
    connect(QApplication::clipboard(), &QClipboard::dataChanged, this, &MainWindow::updateImageActions);
    updateImageActions();
}

void MainWindow::updateImageActions()
{
    if (!m_insertMenu) { return; }
    const bool editable = m_mode != DisplayMode::Preview && !m_editor->isReadOnly();
    m_insertMenu->setEnabled(editable);
    m_insertImageFileAction->setEnabled(editable);
    const auto* mime = QApplication::clipboard()->mimeData();
    const bool available = mime && (mime->hasImage()
        || (mime->hasUrls() && mime->urls().size() == 1 && mime->urls().first().isLocalFile()));
    m_insertClipboardImageAction->setEnabled(editable && available);
}

bool MainWindow::canInsertImage(QString* error) const
{
    if (error) { error->clear(); }
    if (m_mode == DisplayMode::Preview || m_editor->isReadOnly()) {
        if (error) { *error = tr("Переключитесь в режим редактора для вставки изображения."); }
        return false;
    }
    if (m_session->filePath().isEmpty()) {
        if (error) { *error = tr("Сначала сохраните Markdown-документ."); }
        return false;
    }
    return true;
}

void MainWindow::insertImageMarkup(const QString& markdown)
{
    auto cursor = m_editor->textCursor();
    cursor.beginEditBlock();
    cursor.insertText(markdown);
    cursor.endEditBlock();
    m_editor->setTextCursor(cursor);
    m_editor->setFocus();
}

bool MainWindow::insertImageFile(const QString& path, QString* error)
{
    if (!canInsertImage(error)) { return false; }
    const auto result = DocumentImages::importFile(path, m_session->filePath(),
        m_workspace->rootPath(), m_editor->textCursor().selectedText());
    if (!result.error.isEmpty()) {
        if (error) { *error = result.error; }
        return false;
    }
    insertImageMarkup(result.markdown);
    return true;
}

bool MainWindow::insertClipboardImage(QString* error)
{
    if (!canInsertImage(error)) { return false; }
    const auto* mime = QApplication::clipboard()->mimeData();
    if (mime && mime->hasImage()) {
        const auto result = DocumentImages::importImage(QApplication::clipboard()->image(),
            m_session->filePath(), m_workspace->rootPath(), m_editor->textCursor().selectedText());
        if (!result.error.isEmpty()) {
            if (error) { *error = result.error; }
            return false;
        }
        insertImageMarkup(result.markdown);
        return true;
    }
    if (mime && mime->hasUrls() && mime->urls().size() == 1 && mime->urls().first().isLocalFile()) {
        return insertImageFile(mime->urls().first().toLocalFile(), error);
    }
    if (error) { *error = tr("В буфере обмена нет изображения."); }
    return false;
}

void MainWindow::chooseImage()
{
    QStringList patterns;
    for (const auto& format : QImageReader::supportedImageFormats()) {
        patterns.append(QStringLiteral("*.%1").arg(QString::fromLatin1(format)));
    }
    const QString path = QFileDialog::getOpenFileName(this, tr("Вставить изображение"),
        m_settings.value(QStringLiteral("images/lastDirectory"),
            QFileInfo(m_session->filePath()).absolutePath()).toString(),
        tr("Изображения (%1);;Все файлы (*)").arg(patterns.join(QLatin1Char(' '))));
    if (path.isEmpty()) { return; }
    if (m_session->filePath().isEmpty() && !saveDocument()) { return; }
    QString error;
    if (!insertImageFile(path, &error)) {
        QMessageBox::warning(this, tr("Вставка изображения"), error);
        return;
    }
    m_settings.setValue(QStringLiteral("images/lastDirectory"), QFileInfo(path).absolutePath());
}

void MainWindow::pasteImage()
{
    if (m_session->filePath().isEmpty() && !saveDocument()) { return; }
    QString error;
    if (!insertClipboardImage(&error)) {
        QMessageBox::warning(this, tr("Вставка изображения"), error);
    }
}

bool MainWindow::closeDocument()
{
    if (!closeTab(m_tabs->currentIndex())) { return false; }
    m_searchBar->hide();
    m_editor->setFocus();
    return true;
}

bool MainWindow::closeWorkspace(QString* error)
{
    if (m_workspace->rootPath().isEmpty()) {
        return true;
    }
    QList<OpenDocument*> inside;
    for (auto* entry : m_documents->documents()) {
        if (!m_workspace->relativePathForFile(entry->session->filePath()).isEmpty()) { inside.append(entry); }
    }
    if (!confirmDocuments(inside)) { return false; }
    if (!m_workspace->closeDirectory(error)) {
        return false;
    }
    for (auto* entry : inside) { if (!m_documents->remove(entry, error)) { return false; } }
    m_searchBar->hide();
    auto* dock = findChild<QDockWidget*>(QStringLiteral("workspaceDock"));
    dock->setWindowTitle(tr("Документы"));
    dock->setToolTip({});
    updateStatus();
    return true;
}

void MainWindow::setDisplayMode(DisplayMode mode)
{
    if (mode != DisplayMode::Editor && mode != DisplayMode::Preview && mode != DisplayMode::Split) {
        return;
    }
    if (m_mode == DisplayMode::Split && mode != DisplayMode::Split) {
        m_splitState = m_documentSplitter->saveState();
    }
    m_mode = mode;
    m_editor->setVisible(mode != DisplayMode::Preview);
    m_preview->setVisible(mode != DisplayMode::Editor);
    if (mode == DisplayMode::Split && !m_splitState.isEmpty()) {
        m_documentSplitter->restoreState(m_splitState);
    }
    m_modeActions[static_cast<int>(mode)]->setChecked(true);
    m_swapPanelsAction->setEnabled(mode == DisplayMode::Split);
    m_formatToolBar->setVisible(mode != DisplayMode::Preview);
    m_formatMenu->setEnabled(mode != DisplayMode::Preview);
    m_replaceRow->setEnabled(mode != DisplayMode::Preview);
    updateImageActions();
    for (auto* action : m_formatMenu->actions()) {
        action->setEnabled(mode != DisplayMode::Preview);
    }
    if (mode != DisplayMode::Editor) {
        updatePreview();
    } else {
        m_previewTimer->stop();
        // Hidden layouts may change width, font or theme before they are shown again.
        m_previewDirty = true;
        m_preview->invalidate();
    }
    (mode == DisplayMode::Preview ? static_cast<QWidget*>(m_preview)
                                 : static_cast<QWidget*>(m_editor))->setFocus();
}

void MainWindow::setPreviewOnLeft(bool previewOnLeft)
{
    if (m_previewOnLeft == previewOnLeft) {
        return;
    }
    QWidget* focused = QApplication::focusWidget();
    const bool paneFocused = focused && (focused == m_editor || focused == m_preview
        || m_editor->isAncestorOf(focused) || m_preview->isAncestorOf(focused));
    const QList<QScrollBar*> bars{m_editor->verticalScrollBar(), m_editor->horizontalScrollBar(),
                                m_preview->verticalScrollBar(), m_preview->horizontalScrollBar()};
    QList<int> positions;
    for (auto* bar : bars) {
        positions.append(bar->value());
    }
    const auto sizes = m_documentSplitter->sizes();
    m_previewOnLeft = previewOnLeft;
    m_documentSplitter->insertWidget(0, previewOnLeft ? static_cast<QWidget*>(m_preview)
                                                    : static_cast<QWidget*>(m_editor));
    // Widths belong to their panes, regardless of the left/right arrangement.
    m_documentSplitter->setSizes({sizes.at(1), sizes.at(0)});
    m_splitState = m_documentSplitter->saveState();
    if (paneFocused) {
        focused->setFocus(Qt::OtherFocusReason);
    }
    for (qsizetype i = 0; i < bars.size(); ++i) {
        bars.at(i)->setValue(positions.at(i));
    }
}

void MainWindow::documentChanged()
{
    if (m_switchingDocument) { return; }
    const auto source = m_session->sourceText();
    // Reattaching the highlighter also emits textChanged for format updates.
    // Only source changes invalidate rendering or pending viewport restoration.
    if (source == m_lastEditorSource) { return; }
    m_lastEditorSource = source;
    m_statisticsTimer->start();
    m_restorePreviewView = false;
    m_previewDirty = true;
    m_preview->invalidate();
    if (m_mode != DisplayMode::Editor) {
        m_previewTimer->start();
    }
    updateStatus();
}

void MainWindow::updateDocumentStatistics()
{
    m_statisticsTimer->stop();
    const auto statistics = DocumentStatistics::fromText(m_session->sourceText());
    m_statisticsLabel->setText(tr("Слов: %1 · Символов: %2 · Строк: %3")
        .arg(statistics.words).arg(statistics.characters).arg(statistics.lines));
}

void MainWindow::updatePreview()
{
    m_previewTimer->stop();
    if (m_mode == DisplayMode::Editor || !m_previewDirty) {
        return;
    }
    m_preview->render(m_session->sourceText(), m_session->filePath());
    m_previewDirty = false;
}

void MainWindow::updateStatus()
{
    const QString name = m_session->filePath().isEmpty() ? tr("Без имени")
                                                        : QFileInfo(m_session->filePath()).fileName();
    setWindowTitle(QStringLiteral("%1[*] — MDGUI").arg(name));
    setWindowModified(m_session->isModified());
    setWindowFilePath(m_session->filePath());
    const QTextCursor cursor = m_editor->textCursor();
    m_positionLabel->setText(tr("Стр. %1, стлб. %2")
                                .arg(cursor.blockNumber() + 1).arg(cursor.positionInBlock() + 1));
    m_encodingLabel->setText(m_session->encodingDescription());
    if (m_closeDocumentAction) {
        m_closeDocumentAction->setEnabled(m_documents->documents().size() > 1 || !m_session->filePath().isEmpty()
            || !m_session->document()->isEmpty() || m_session->isModified());
        m_closeWorkspaceAction->setEnabled(!m_workspace->rootPath().isEmpty());
    }
}

bool MainWindow::openDocument(const QString& path, QString* error)
{
    const bool alreadyOpen = m_documents->find(path);
    if (!m_documents->open(path, error)) {
        return false;
    }
    if (!alreadyOpen) { m_editor->moveCursor(QTextCursor::Start); m_preview->verticalScrollBar()->setValue(0); }
    m_settings.setValue(QStringLiteral("files/lastDirectory"), QFileInfo(path).absolutePath());
    rememberPath(m_session->filePath(), false);
    return true;
}

bool MainWindow::maybeSave()
{
    if (!m_session->isModified()) {
        return true;
    }
    const auto choice = QMessageBox::warning(this, tr("Несохранённые изменения"),
                                             tr("Сохранить изменения текущего документа?"),
                                             QMessageBox::Save | QMessageBox::Discard
                                                 | QMessageBox::Cancel,
                                             QMessageBox::Save);
    if (choice == QMessageBox::Save) {
        return saveDocument();
    }
    return choice == QMessageBox::Discard;
}

void MainWindow::newDocument()
{
    m_documents->create();
    m_editor->setFocus();
}

void MainWindow::chooseDocument()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Открыть Markdown"), m_settings.value(QStringLiteral("files/lastDirectory")).toString(),
        tr("Markdown (*.md *.markdown *.MD *.MARKDOWN);;Все файлы (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!openDocument(path, &error)) {
        QMessageBox::warning(this, tr("Открытие документа"), error);
    }
}

bool MainWindow::openWorkspace(const QString& path, QString* error)
{
    if (!m_workspace->openDirectory(path, error)) {
        return false;
    }
    m_settings.setValue(QStringLiteral("files/lastWorkspace"), m_workspace->rootPath());
    rememberPath(m_workspace->rootPath(), true);
    auto* dock = findChild<QDockWidget*>(QStringLiteral("workspaceDock"));
    dock->setWindowTitle(QFileInfo(m_workspace->rootPath()).fileName());
    dock->setToolTip(m_workspace->rootPath());
    dock->show();
    const QString restoredDocument = m_workspace->layout().activeDocument;
    m_restoringTree = true;
    if (!restoredDocument.isEmpty()) {
        QString documentError;
        if (!openDocument(QDir(m_workspace->rootPath()).filePath(restoredDocument), &documentError)) {
            statusBar()->showMessage(documentError, 10000);
        }
    } else {
        // Changing the workspace does not reactivate an already active tab.
        m_workspace->setActiveDocument(m_session->filePath());
    }
    restoreTreeState();
    return true;
}

void MainWindow::chooseWorkspace()
{
    const QString path = QFileDialog::getExistingDirectory(this, tr("Открыть рабочий каталог"),
        m_settings.value(QStringLiteral("files/lastWorkspace")).toString());
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!openWorkspace(path, &error) && !error.isEmpty()) {
        QMessageBox::warning(this, tr("Открытие каталога"), error);
    }
}

void MainWindow::activateTreeDocument(const QModelIndex& index)
{
    auto* model = m_workspace->model();
    if (!index.isValid() || model->isDirectory(index)) {
        return;
    }
    const QString path = model->absolutePath(index);
    if (path == m_session->filePath()) {
        return;
    }
    QString error;
    if (!openDocument(path, &error)) {
        QMessageBox::warning(this, tr("Открытие документа"), error);
        selectActiveDocument();
    }
}

void MainWindow::selectActiveDocument()
{
    if (m_restoringTree) {
        return;
    }
    auto* model = m_workspace->model();
    const auto index = model->indexForPath(m_workspace->relativePathForFile(m_session->filePath()));
    if (index.isValid()) {
        for (auto parent = index.parent(); parent.isValid(); parent = parent.parent()) {
            m_tree->expand(parent);
        }
        m_tree->setCurrentIndex(index);
        m_tree->scrollTo(index);
    }
}

void MainWindow::restoreTreeState()
{
    m_restoringTree = true;
    const QSignalBlocker blocker(m_tree->selectionModel());
    auto* model = m_workspace->model();
    for (const auto& path : m_workspace->layout().expanded) {
        m_tree->expand(model->indexForPath(path));
    }
    const auto selected = model->indexForPath(m_workspace->layout().selected);
    if (selected.isValid()) {
        m_tree->setCurrentIndex(selected);
    }
    m_restoringTree = false;
    if (m_moveUpAction) {
        m_moveUpAction->setEnabled(selected.isValid() && selected.row() > 0);
        m_moveDownAction->setEnabled(selected.isValid() && selected.row() + 1
                                      < model->rowCount(selected.parent()));
    }
}

bool MainWindow::saveDocument(bool saveAs)
{
    QString path = m_session->filePath();
    if (saveAs || path.isEmpty()) {
        path = QFileDialog::getSaveFileName(this, tr("Сохранить Markdown"),
                                           path.isEmpty() ? QDir(m_workspace->rootPath().isEmpty()
                                               ? QDir::currentPath() : m_workspace->rootPath())
                                               .filePath(QStringLiteral("document.md")) : path,
                                           tr("Markdown (*.md *.markdown);;Все файлы (*)"), nullptr,
                                           QFileDialog::DontConfirmOverwrite);
        if (path.isEmpty()) {
            return false;
        }
    }
    if (auto* existing = m_documents->find(path); existing && existing->session != m_session) {
        QMessageBox::warning(this, tr("Сохранение документа"),
            tr("Этот путь открыт в другой вкладке. Закройте её или выберите другое имя.")); return false;
    }
    std::optional<DocumentSaveAs::Mode> mode = DocumentSaveAs::Mode::Rebase;
    const QString originalDirectory = m_session->filePath().isEmpty() ? QDir::currentPath()
        : QFileInfo(m_session->filePath()).absolutePath();
    if (QFileInfo(DocumentSession::normalizedPath(path)).absolutePath() != originalDirectory) {
        const auto links = DocumentLinks::relativeLinks(m_session->sourceText());
        if (!links.isEmpty()) {
            mode = chooseSaveAsMode(links, this);
            if (!mode) { return false; }
        }
    }
    QString error;
    bool cancelled = false;
    const auto save = [&](bool overwrite) {
        std::unique_ptr<QProgressDialog> progress;
        QElapsedTimer pump;
        const auto report = [&](int done, int total) {
            if (total == 0) { return true; }
            if (!progress) {
                progress = std::make_unique<QProgressDialog>(tr("Копирование вложений…"), tr("Отмена"),
                                                            0, total, this);
                progress->setObjectName(QStringLiteral("saveAsProgress"));
                progress->setWindowModality(Qt::WindowModal);
                progress->setMinimumDuration(0);
                progress->setAutoClose(false);
                progress->setAutoReset(false);
                progress->show();
                pump.start();
            }
            progress->setValue(done);
            if (pump.elapsed() >= 25) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
                pump.restart();
            }
            cancelled = progress->wasCanceled();
            return !cancelled;
        };
        return DocumentSaveAs::save(*m_session, path, *mode, overwrite, &error,
            *mode == DocumentSaveAs::Mode::CopyAttachments ? DocumentSaveAs::Progress(report)
                                                          : DocumentSaveAs::Progress());
    };
    auto result = save(false);
    if (result == DocumentSession::SaveResult::Conflict) {
        const auto answer = QMessageBox::warning(
            this, tr("Конфликт сохранения"),
            error + tr("\nПерезаписать файл текущим текстом из редактора?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            return false;
        }
        result = save(true);
    }
    if (result != DocumentSession::SaveResult::Saved) {
        if (cancelled) { return false; }
        QMessageBox::warning(this, tr("Сохранение документа"), error);
        return false;
    }
    statusBar()->showMessage(tr("Документ сохранён"), 3000);
    rememberPath(m_session->filePath(), false);
    m_settings.setValue(QStringLiteral("files/lastDirectory"), QFileInfo(m_session->filePath()).absolutePath());
    return true;
}

void MainWindow::printDocument(bool preview)
{
    if (m_printing || m_export->isBusy()) { return; }
    QScopedValueRollback guard(m_printing, true);
    m_exportAction->setEnabled(false);
    showDocumentPrintDialog(m_session->sourceText(), m_session->filePath(), m_settings, preview, this);
    m_exportAction->setEnabled(true);
}

void MainWindow::chooseExport()
{
    if (m_export->isBusy()) {
        return;
    }
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("exportOptions"));
    dialog.setWindowTitle(tr("Экспорт документа"));
    dialog.setMinimumWidth(440);
    auto* layout = new QVBoxLayout(&dialog);
    auto* profiles = new ExportProfileWidget(m_settings, &dialog);
    layout->addWidget(profiles);
    auto* tabs = new QTabWidget(&dialog);
    tabs->setObjectName(QStringLiteral("exportTabs"));
    auto* basic = new QWidget(tabs);
    auto* basicLayout = new QFormLayout(basic);
    auto* pageInput = new ExportPageWidget(m_settings, tabs);
    auto* diagramInput = new ExportDiagramWidget(m_settings, tabs);
    auto* paragraphInput = new ExportParagraphWidget(m_settings, tabs);
    auto* textInput = new QStackedWidget(tabs);
    textInput->setObjectName(QStringLiteral("exportTextProfiles"));
    auto* odtTextInput = new ExportOdtTextWidget(m_settings, textInput);
    auto* htmlTextInput = new ExportHtmlTextWidget(m_settings, textInput);
    auto* epubTextInput = new ExportEpubTextWidget(m_settings, textInput);
    textInput->addWidget(odtTextInput);
    textInput->addWidget(htmlTextInput);
    textInput->addWidget(epubTextInput);
    auto* unsupportedText = new QLabel(tr("Отдельный профиль шрифта обычных абзацев доступен "
        "для HTML, ODT и EPUB. Шрифт и кегль PDF находятся на вкладке «Основное». "
        "Профили HTML/ODT/EPUB сохраняются, но не применяются к другим форматам."), textInput);
    unsupportedText->setWordWrap(true);
    textInput->addWidget(unsupportedText);
    tabs->addTab(basic, tr("Основное"));
    tabs->addTab(pageInput, tr("Страница"));
    tabs->addTab(paragraphInput, tr("Абзац"));
    tabs->addTab(diagramInput, tr("Диаграммы"));
    tabs->addTab(textInput, tr("Шрифт текста"));
    layout->addWidget(tabs);
    auto* formatInput = new QComboBox(&dialog);
    formatInput->setObjectName(QStringLiteral("exportFormat"));
    const ExportService::Format formats[] = {ExportService::Format::Pdf, ExportService::Format::Odt,
        ExportService::Format::Html, ExportService::Format::Epub, ExportService::Format::Fb2};
    for (const auto format : formats) {
        formatInput->addItem(ExportService::extension(format).toUpper(), static_cast<int>(format));
    }
    const int savedFormat = m_settings.value(QStringLiteral("export/format"), 2).toInt();
    formatInput->setCurrentIndex(savedFormat >= 0 && savedFormat < 5 ? savedFormat : 2);
    auto* titleInput = new QLineEdit(QFileInfo(m_session->filePath()).completeBaseName(), &dialog);
    titleInput->setObjectName(QStringLiteral("exportTitle"));
    auto* authorInput = new QLineEdit(m_settings.value(QStringLiteral("export/author")).toString(), &dialog);
    authorInput->setObjectName(QStringLiteral("exportAuthor"));
    auto* fontInput = new FontFamilyPicker(QStringLiteral("exportPdfFont"), &dialog);
    fontInput->setText(m_settings.value(QStringLiteral("export/pdfFont"),
                                      QStringLiteral("DejaVu Serif")).toString());
    auto* monoFontInput = new FontFamilyPicker(QStringLiteral("exportPdfMonoFont"), &dialog, true);
    monoFontInput->setText(m_settings.value(QStringLiteral("export/pdfMonoFont"),
                                          QStringLiteral("DejaVu Sans Mono")).toString());
    monoFontInput->setSelectionNote(tr(
        "При искажении диакритики в коде попробуйте Liberation Mono, если он установлен. "
        "Результат зависит от начертания; проверьте готовый PDF."));
    auto* sizeInput = new QComboBox(&dialog);
    sizeInput->setObjectName(QStringLiteral("exportPdfSize"));
    sizeInput->addItem(tr("По умолчанию"), 0);
    for (const int size : {10, 11, 12}) {
        sizeInput->addItem(tr("%1 пт").arg(size), size);
    }
    sizeInput->setCurrentIndex(sizeInput->findData(
        static_cast<int>(PdfTextOptions::load(m_settings).size)));
    sizeInput->setToolTip(tr("Кегль базового текста PDF/XeLaTeX. Стандартный шаблон "
                            "поддерживает 10, 11 и 12 пт; заголовки и код используют его стили."));
    auto* vectorMathInput = new QCheckBox(tr("Векторные формулы (XeLaTeX)"), &dialog);
    vectorMathInput->setObjectName(QStringLiteral("exportPdfVectorMath"));
    vectorMathInput->setChecked(m_settings.value(QStringLiteral("export/pdfVectorMath"), false).toBool());
    vectorMathInput->setToolTip(tr("Формулы MicroTeX со встроенными шрифтами, без PNG. "
        "Для других движков PDF используются PNG. Настройка сохраняется при смене формата."));
    auto* editableMathInput = new QCheckBox(tr("Редактируемые формулы ODT"), &dialog);
    editableMathInput->setObjectName(QStringLiteral("exportOdtEditableMath"));
    editableMathInput->setChecked(m_settings.value(QStringLiteral("export/odtEditableMath"), false).toBool());
    editableMathInput->setToolTip(tr("Объекты LibreOffice Math; неподдержанные формулы сохраняются "
        "как PNG с предупреждением. Исходный TeX сохраняется в метаданных экспорта."));
    auto* mathmlInput = new QCheckBox(tr("MathML в HTML/EPUB (с запасным PNG)"), &dialog);
    mathmlInput->setObjectName(QStringLiteral("exportHtmlEpubMathml"));
    mathmlInput->setChecked(m_settings.value(QStringLiteral("export/htmlEpubMathml"), false).toBool());
    mathmlInput->setToolTip(tr("Встраиваются MathML, математический шрифт и PNG. Выбор представления "
        "зависит от читалки; неподдержанные формулы остаются PNG. Настройка сохраняется при смене формата."));
    auto* dependencyLabel = new QLabel(&dialog);
    dependencyLabel->setWordWrap(true);
    basicLayout->addRow(tr("Формат:"), formatInput);
    basicLayout->addRow(tr("Заголовок:"), titleInput);
    basicLayout->addRow(tr("Автор:"), authorInput);
    basicLayout->addRow(tr("Шрифт PDF:"), fontInput);
    basicLayout->addRow(tr("Шрифт кода PDF:"), monoFontInput);
    basicLayout->addRow(tr("Кегль PDF/XeLaTeX:"), sizeInput);
    basicLayout->addRow(vectorMathInput);
    basicLayout->addRow(editableMathInput);
    basicLayout->addRow(mathmlInput);
    layout->addWidget(dependencyLabel);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel
                                        | QDialogButtonBox::RestoreDefaults, &dialog);
    layout->addWidget(buttons);
    buttons->button(QDialogButtonBox::RestoreDefaults)->setObjectName(QStringLiteral("exportReset"));
    buttons->button(QDialogButtonBox::RestoreDefaults)->setText(tr("Сбросить настройки"));
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &dialog,
        [pageInput, paragraphInput, diagramInput, fontInput, monoFontInput, sizeInput, odtTextInput,
         htmlTextInput, epubTextInput, vectorMathInput, editableMathInput, mathmlInput] {
            pageInput->setOptions({});
            paragraphInput->setOptions({});
            diagramInput->reset();
            fontInput->setText(QStringLiteral("DejaVu Serif"));
            monoFontInput->setText(QStringLiteral("DejaVu Sans Mono"));
            sizeInput->setCurrentIndex(0);
            vectorMathInput->setChecked(false);
            editableMathInput->setChecked(false);
            mathmlInput->setChecked(false);
            odtTextInput->setOptions({});
            htmlTextInput->setOptions({});
            epubTextInput->setOptions({});
        });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto updateOptions = [this, &dialog, formatInput, fontInput, monoFontInput, sizeInput, pageInput,
                                paragraphInput, diagramInput, odtTextInput, htmlTextInput, epubTextInput,
                                textInput, buttons, dependencyLabel, vectorMathInput, editableMathInput, mathmlInput] {
        const auto format = static_cast<ExportService::Format>(formatInput->currentData().toInt());
        const bool pdf = format == ExportService::Format::Pdf;
        const bool available = m_export->isAvailable(format);
        const bool html = format == ExportService::Format::Html;
        const bool odt = format == ExportService::Format::Odt;
        const bool epub = format == ExportService::Format::Epub;
        odtTextInput->setSupported(odt);
        htmlTextInput->setSupported(html);
        epubTextInput->setSupported(epub);
        textInput->setCurrentIndex(html ? 1 : odt ? 0 : epub ? 2 : 3);
        const bool fontValid = (!odt || !odtTextInput->options().enabled || odtTextInput->options().isValid())
            && (!html || !htmlTextInput->options().enabled || htmlTextInput->options().isValid())
            && (!epub || !epubTextInput->options().enabled || epubTextInput->options().isValid());
        const bool paragraphSupported = html || odt || epub || (pdf
            && QFileInfo(m_export->pdfEngine()).baseName() == QStringLiteral("xelatex"));
        paragraphInput->setSupported(paragraphSupported, epub ? ExportParagraphWidget::Format::Epub
            : odt ? ExportParagraphWidget::Format::Odt
            : pdf ? ExportParagraphWidget::Format::Pdf : ExportParagraphWidget::Format::Html);
        const bool pageSupported = format == ExportService::Format::Odt || html
            || (pdf && QFileInfo(m_export->pdfEngine()).baseName() != QStringLiteral("typst"));
        fontInput->setEnabled(pdf);
        monoFontInput->setEnabled(pdf);
        sizeInput->setEnabled(pdf
            && QFileInfo(m_export->pdfEngine()).baseName() == QStringLiteral("xelatex"));
        vectorMathInput->setEnabled(pdf
            && QFileInfo(m_export->pdfEngine()).baseName() == QStringLiteral("xelatex"));
        editableMathInput->setEnabled(odt);
        mathmlInput->setEnabled(html || format == ExportService::Format::Epub);
        pageInput->setEnabled(pageSupported);
        const bool ebook = format == ExportService::Format::Epub || format == ExportService::Format::Fb2;
        diagramInput->setPaginationSupported((pageSupported && !html) || ebook);
        const auto paragraph = paragraphInput->options();
        const bool paragraphFits = !pageSupported || !paragraphSupported || !paragraph.enabled
            || paragraph.firstLineMm < pageInput->options().contentSizeMm().width();
        buttons->button(QDialogButtonBox::Ok)->setEnabled(available
            && (!pageSupported || pageInput->options().isValid()) && paragraphFits && fontValid);
        dependencyLabel->setText(!available
            ? tr("Нужен Pandoc; для PDF также установите Typst или XeLaTeX.")
            : !fontValid ? tr("%1: укажите допустимое имя шрифта и кегль 8–36 пт.")
                              .arg(ExportService::extension(format).toUpper())
            : !paragraphFits ? tr("Отступ первой строки должен быть меньше ширины области текста.")
            : pdf ? tr("Движок PDF: %1. Оба шрифта должны поддерживать кириллицу. %2")
                        .arg(QFileInfo(m_export->pdfEngine()).fileName(), pageSupported
                            ? tr("Настройки страницы применяются к результату.")
                            : tr("Для Typst пока используется A4 с полями 25 мм; другой размер требует XeLaTeX."))
                  : format == ExportService::Format::Odt
                      ? tr("ODT: страница и крупные фрагменты применяются к результату; "
                           "изображения и подписи связаны стилями. Экспортируется текущий текст.")
                      : ebook ? tr("EPUB/FB2: обзор и экранные фрагменты; масштаб и переносы зависят "
                                   "от читалки. Формат бумаги не применяется.")
                      : tr("HTML: размер и поля применяются только при печати; экранный вид не "
                           "фиксируется по страницам. Диалог печати может переопределить профиль."));
        dialog.adjustSize();
    };
    connect(formatInput, &QComboBox::currentIndexChanged, &dialog, updateOptions);
    pageInput->changed = updateOptions;
    paragraphInput->changed = updateOptions;
    odtTextInput->changed = updateOptions;
    htmlTextInput->changed = updateOptions;
    epubTextInput->changed = updateOptions;
    profiles->capture = [=] {
        ExportProfile profile;
        profile.format = static_cast<ExportService::Format>(formatInput->currentData().toInt());
        auto& options = profile.options;
        options.pdfFont = fontInput->text().trimmed();
        options.pdfMonoFont = monoFontInput->text().trimmed();
        options.pdfText.size = static_cast<PdfTextOptions::Size>(sizeInput->currentData().toInt());
        options.pdfVectorMath = vectorMathInput->isChecked();
        options.odtEditableMath = editableMathInput->isChecked();
        options.htmlEpubMathml = mathmlInput->isChecked();
        options.page = pageInput->options();
        options.paragraph = paragraphInput->options();
        options.diagrams = diagramInput->storedOptions();
        options.odtText = odtTextInput->options();
        options.htmlText = htmlTextInput->options();
        options.epubText = epubTextInput->options();
        return profile;
    };
    profiles->apply = [=](const ExportProfile& profile) {
        const auto& options = profile.options;
        fontInput->setText(options.pdfFont);
        monoFontInput->setText(options.pdfMonoFont);
        sizeInput->setCurrentIndex(sizeInput->findData(static_cast<int>(options.pdfText.size)));
        vectorMathInput->setChecked(options.pdfVectorMath);
        editableMathInput->setChecked(options.odtEditableMath);
        mathmlInput->setChecked(options.htmlEpubMathml);
        pageInput->setOptions(options.page);
        paragraphInput->setOptions(options.paragraph);
        diagramInput->setOptions(options.diagrams);
        odtTextInput->setOptions(options.odtText);
        htmlTextInput->setOptions(options.htmlText);
        epubTextInput->setOptions(options.epubText);
        formatInput->setCurrentIndex(formatInput->findData(static_cast<int>(profile.format)));
        updateOptions();
    };
    updateOptions();
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const auto format = static_cast<ExportService::Format>(formatInput->currentData().toInt());
    const QString suffix = ExportService::extension(format);
    const QFileInfo sourceInfo(m_session->filePath());
    const QString name = m_session->filePath().isEmpty() ? QStringLiteral("document")
                                                        : sourceInfo.completeBaseName();
    const QString directory = m_settings.value(QStringLiteral("export/directory"),
        m_session->filePath().isEmpty() ? QDir::currentPath() : sourceInfo.absolutePath()).toString();
    QString target = QFileDialog::getSaveFileName(this, tr("Экспорт в %1").arg(suffix.toUpper()),
        QDir(directory).filePath(name + QLatin1Char('.') + suffix),
        tr("Документ %1 (*.%2)").arg(suffix.toUpper(), suffix), nullptr,
        QFileDialog::DontConfirmOverwrite);
    if (target.isEmpty()) {
        return;
    }
    if (!target.endsWith(QLatin1Char('.') + suffix, Qt::CaseInsensitive)) {
        target += QLatin1Char('.') + suffix;
    }
    ExportOptions options;
    options.pdfVectorMath = vectorMathInput->isChecked();
    options.odtEditableMath = editableMathInput->isChecked();
    options.htmlEpubMathml = mathmlInput->isChecked();
    if (format == ExportService::Format::Odt) {
        options.odtText = odtTextInput->options().enabled ? odtTextInput->options() : OdtTextOptions{};
    }
    if (format == ExportService::Format::Html) {
        options.htmlText = htmlTextInput->options().enabled ? htmlTextInput->options() : HtmlTextOptions{};
    }
    if (format == ExportService::Format::Epub) {
        options.epubText = epubTextInput->options().enabled ? epubTextInput->options() : EpubTextOptions{};
    }
    if (sizeInput->isEnabled()) {
        options.pdfText.size = static_cast<PdfTextOptions::Size>(sizeInput->currentData().toInt());
    }
    options.diagrams = diagramInput->options();
    if (format == ExportService::Format::Html || format == ExportService::Format::Odt
        || format == ExportService::Format::Epub
        || (format == ExportService::Format::Pdf
        && QFileInfo(m_export->pdfEngine()).baseName() == QStringLiteral("xelatex"))) {
        options.paragraph = paragraphInput->options();
    }
    if (format == ExportService::Format::Odt || format == ExportService::Format::Html
        || (format == ExportService::Format::Pdf
        && QFileInfo(m_export->pdfEngine()).baseName() != QStringLiteral("typst"))) {
        options.page = pageInput->options();
    }
    options.title = titleInput->text();
    options.author = authorInput->text();
    options.pdfFont = fontInput->text().trimmed();
    if (options.pdfFont.isEmpty()) {
        options.pdfFont = QStringLiteral("DejaVu Serif");
    }
    options.pdfMonoFont = monoFontInput->text().trimmed();
    if (options.pdfMonoFont.isEmpty()) {
        options.pdfMonoFont = QStringLiteral("DejaVu Sans Mono");
    }
    if (QFileInfo::exists(target)) {
        if (QMessageBox::question(this, tr("Перезапись результата"),
            tr("Файл уже существует. Заменить его после успешного экспорта?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
        options.overwrite = true;
    }
    QString error;
    if (!m_export->start(m_session->sourceText(), m_session->filePath(), target, format, options, &error)) {
        QMessageBox::warning(this, tr("Экспорт"), error);
        return;
    }
    m_settings.setValue(QStringLiteral("export/format"), formatInput->currentIndex());
    m_settings.setValue(QStringLiteral("export/author"), options.author);
    m_settings.setValue(QStringLiteral("export/pdfFont"), options.pdfFont);
    m_settings.setValue(QStringLiteral("export/pdfMonoFont"), options.pdfMonoFont);
    m_settings.setValue(QStringLiteral("export/pdfVectorMath"), vectorMathInput->isChecked());
    m_settings.setValue(QStringLiteral("export/odtEditableMath"), editableMathInput->isChecked());
    m_settings.setValue(QStringLiteral("export/htmlEpubMathml"), mathmlInput->isChecked());
    // Preserve the PDF profile when exporting a format which cannot apply it.
    PdfTextOptions{static_cast<PdfTextOptions::Size>(sizeInput->currentData().toInt())}.save(m_settings);
    diagramInput->save(m_settings);
    odtTextInput->save(m_settings);
    htmlTextInput->save(m_settings);
    epubTextInput->save(m_settings);
    paragraphInput->save(m_settings);
    if (pageInput->isEnabled()) {
        pageInput->save(m_settings);
    }
    m_settings.setValue(QStringLiteral("export/directory"), QFileInfo(target).absolutePath());
}

void MainWindow::showSearch()
{
    m_searchBar->show();
    const QString selected = m_mode == DisplayMode::Preview ? m_preview->textCursor().selectedText()
                                                          : m_editor->textCursor().selectedText();
    if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator)) {
        m_searchInput->setText(selected);
    }
    m_searchInput->setFocus();
    m_searchInput->selectAll();
}

TextSearch::Query MainWindow::searchQuery() const
{
    return {m_searchInput->text(), m_searchCase->isChecked(), m_searchWords->isChecked()};
}

void MainWindow::findText(bool backwards)
{
    const auto query = searchQuery();
    if (query.text.isEmpty()) { showSearch(); return; }
    const bool preview = m_mode == DisplayMode::Preview;
    auto cursor = preview ? m_preview->textCursor() : m_editor->textCursor();
    const auto match = TextSearch::find(TextSearch::source(*cursor.document()), query,
        backwards ? cursor.selectionStart() : cursor.selectionEnd(), backwards);
    if (!match) { statusBar()->showMessage(tr("Текст не найден"), 3000); return; }
    cursor.setPosition(match->start); cursor.setPosition(match->start + match->length, QTextCursor::KeepAnchor);
    if (preview) { m_preview->setTextCursor(cursor); m_preview->ensureCursorVisible(); }
    else { m_editor->setTextCursor(cursor); m_editor->ensureCursorVisible(); }
}

void MainWindow::showReplace()
{
    if (m_mode == DisplayMode::Preview) { setDisplayMode(DisplayMode::Split); }
    showSearch(); m_replaceRow->show();
}

void MainWindow::replaceNext()
{
    if (m_mode == DisplayMode::Preview || m_editor->isReadOnly()) { return; }
    const auto query = searchQuery();
    if (query.text.isEmpty()) { m_searchInput->setFocus(); return; }
    const auto text = m_session->sourceText();
    auto cursor = m_editor->textCursor();
    std::optional<TextSearch::Match> match;
    if (cursor.hasSelection() && cursor.selectionEnd() - cursor.selectionStart() == query.text.size()
        && TextSearch::matchesAt(text, query, cursor.selectionStart())) {
        match = TextSearch::Match{cursor.selectionStart(), static_cast<int>(query.text.size())};
    } else { match = TextSearch::find(text, query, cursor.selectionEnd()); }
    if (!match) { statusBar()->showMessage(tr("Текст не найден"), 3000); return; }
    const QString replacement = m_replaceInput->text();
    cursor.setPosition(match->start); cursor.setPosition(match->start + match->length, QTextCursor::KeepAnchor);
    const bool changed = text.mid(match->start, match->length) != replacement;
    if (changed) {
        cursor.beginEditBlock(); cursor.insertText(replacement); cursor.endEditBlock();
    } else { cursor.clearSelection(); }
    m_editor->setTextCursor(cursor);
    findText();
    statusBar()->showMessage(changed ? tr("Заменено совпадений: 1") : tr("Совпадение уже содержит этот текст"), 4000);
}

void MainWindow::replaceAll()
{
    if (m_mode == DisplayMode::Preview || m_editor->isReadOnly()) { return; }
    if (m_searchInput->text().isEmpty()) { m_searchInput->setFocus(); return; }
    const auto result = TextSearch::replaceAll(*m_session->document(), searchQuery(), m_replaceInput->text());
    statusBar()->showMessage(result.error.isEmpty() ? tr("Заменено совпадений: %1").arg(result.count) : result.error, 6000);
}

void MainWindow::showProjectSearch()
{
    if (m_workspace->rootPath().isEmpty()) { return; }
    if (auto* existing = findChild<ProjectSearchDialog*>("projectSearchDialog")) {
        if (existing->isVisible()) { existing->raise(); existing->activateWindow(); return; }
        existing->setObjectName({}); existing->close();
    }
    auto query = searchQuery();
    QString selected = m_editor->textCursor().selectedText();
    if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator)) { query.text = selected; }
    auto* dialog = new ProjectSearchDialog(m_workspace, m_session, query, this, m_documents);
    connect(dialog, &ProjectSearchDialog::sourceRequested, this, &MainWindow::locateSource);
    dialog->show();
}

void MainWindow::locateSource(const QString& path, int position, int length, const QByteArray& expectedHash)
{
    const auto stale = [this] {
        statusBar()->showMessage(tr("Документ изменился после поиска или проверки. Обновите результаты."), 15000);
    };
    if (path != m_session->filePath()) {
        DocumentSession candidate;
        QString error;
        auto* existing = m_documents->find(path);
        if (!existing && !candidate.openFile(path, &error)) { statusBar()->showMessage(error, 15000); return; }
        const auto text = existing ? existing->session->sourceText() : candidate.sourceText();
        if (AttachmentCheck::sourceHash(text) != expectedHash) { stale(); return; }
        if (!openDocument(path, &error)) { statusBar()->showMessage(error, 15000); return; }
    }
    if (AttachmentCheck::sourceHash(m_session->sourceText()) != expectedHash) { stale(); return; }
    if (m_mode == DisplayMode::Preview) { setDisplayMode(DisplayMode::Split); }
    auto cursor = m_editor->textCursor();
    const int last = m_session->document()->characterCount() - 1;
    cursor.setPosition(qBound(0, position, last));
    cursor.setPosition(qBound(0, position + length, last), QTextCursor::KeepAnchor);
    m_editor->setTextCursor(cursor); m_editor->centerCursor(); m_editor->setFocus();
}

void MainWindow::goToLine()
{
    bool accepted = false;
    const int line = QInputDialog::getInt(this, tr("Перейти к строке"), tr("Номер строки:"),
                                         m_editor->textCursor().blockNumber() + 1, 1,
                                         m_session->document()->blockCount(), 1, &accepted);
    if (!accepted) {
        return;
    }
    if (m_mode == DisplayMode::Preview) {
        setDisplayMode(DisplayMode::Editor);
    }
    m_editor->setTextCursor(QTextCursor(m_session->document()->findBlockByNumber(line - 1)));
    m_editor->centerCursor();
    m_editor->setFocus();
}

void MainWindow::restoreSettings()
{
    restoreGeometry(m_settings.value(QStringLiteral("window/geometry")).toByteArray());
    restoreState(m_settings.value(QStringLiteral("window/state")).toByteArray());
    m_previewOnLeft = m_settings.value(QStringLiteral("window/previewOnLeft"), false).toBool();
    m_documentSplitter->insertWidget(0, m_previewOnLeft ? static_cast<QWidget*>(m_preview)
                                                     : static_cast<QWidget*>(m_editor));
    m_swapPanelsAction->setChecked(m_previewOnLeft);
    m_splitState = m_settings.value(QStringLiteral("window/splitter")).toByteArray();
    const int mode = m_settings.value(QStringLiteral("window/mode"), 2).toInt();
    // Start outside split mode so restoring a single-pane mode cannot overwrite saved widths.
    m_mode = DisplayMode::Editor;
    setDisplayMode(mode >= 0 && mode <= 2 ? static_cast<DisplayMode>(mode) : DisplayMode::Split);
}

void MainWindow::persistSettings()
{
    m_workspace->flush();
    if (m_mode == DisplayMode::Split) {
        m_splitState = m_documentSplitter->saveState();
    }
    m_settings.setValue(QStringLiteral("window/geometry"), saveGeometry());
    m_settings.setValue(QStringLiteral("window/state"), saveState());
    m_settings.setValue(QStringLiteral("window/splitter"), m_splitState);
    m_settings.setValue(QStringLiteral("window/mode"), static_cast<int>(m_mode));
    m_settings.setValue(QStringLiteral("window/previewOnLeft"), m_previewOnLeft);
    m_settings.setValue(QStringLiteral("editor/wordWrap"),
                        m_editor->lineWrapMode() != QPlainTextEdit::NoWrap);
    m_settings.sync();
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (m_printing) { event->ignore(); return; }
    if (m_export->isBusy()) {
        event->ignore();
        if (QMessageBox::question(this, tr("Экспорт выполняется"),
            tr("Отменить экспорт и закрыть окно?"), QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No) == QMessageBox::Yes) {
            m_closeAfterExport = true;
            if (m_export->isBusy()) {
                m_export->cancel();
            } else {
                // Conversion may finish while the confirmation runs its nested event loop.
                m_closeAfterExport = false;
                QTimer::singleShot(0, this, [this] { close(); });
            }
        }
        return;
    }
    if (!confirmDocuments(m_documents->documents())) {
        event->ignore();
        return;
    }
    QString layoutError;
    if (!m_workspace->flush(&layoutError)) {
        const auto answer = QMessageBox::warning(this, tr("Layout не сохранён"),
            layoutError + tr("\nВыйти без сохранения текущего порядка дерева?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            event->ignore();
            return;
        }
    }
    QString recoveryError;
    for (auto* entry : m_documents->documents()) {
        if (!entry->recovery->discard(&recoveryError)) {
            QMessageBox::warning(this, tr("Черновик не удалён"), recoveryError);
        }
    }
    persistSettings();
    event->accept();
}
