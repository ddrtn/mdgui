#pragma once

#include <QMainWindow>

class QAction;
class QCheckBox;
namespace TextSearch { struct Query; }
class DocumentSession;
class DocumentRecovery;
class DocumentManager;
class OpenDocument;
class DocumentChangesBar;
class DocumentNavigation;
class QTabBar;
class ExportService;
class MarkdownEditor;
class MarkdownPreview;
class QCloseEvent;
class QLabel;
class QLineEdit;
class QMenu;
class QToolBar;
class QProgressDialog;
class QSettings;
class QSplitter;
class QTimer;
class QTreeView;
class WorkspaceController;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    enum class DisplayMode { Editor = 0, Preview = 1, Split = 2 };
    Q_ENUM(DisplayMode)

    explicit MainWindow(QSettings& settings, QWidget* parent = nullptr);
    DisplayMode displayMode() const;
    void setDisplayMode(DisplayMode mode);
    DocumentSession* session() const;
    MarkdownEditor* editor() const;
    MarkdownPreview* preview() const;
    bool openDocument(const QString& path, QString* error = nullptr);
    bool openWorkspace(const QString& path, QString* error = nullptr);
    bool closeDocument();
    bool closeWorkspace(QString* error = nullptr);
    bool insertImageFile(const QString& path, QString* error = nullptr);
    bool insertClipboardImage(QString* error = nullptr);
    WorkspaceController* workspace() const;
    ExportService* exportService() const;
    DocumentRecovery* recovery() const;
    DocumentManager* documents() const;
    void showRecoveryDialog(bool startup = false);
    void persistSettings();

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void createActions();
    void activateDocument();
    void rememberView(OpenDocument* document);
    void updateTabs();
    bool closeTab(int index);
    bool confirmDocuments(const QList<OpenDocument*>& documents);
    void createThemeMenu(QMenu* viewMenu);
    void createDocumentActions(QMenu* fileMenu);
    void createFormattingActions();
    void createImageActions();
    void updateImageActions();
    bool canInsertImage(QString* error) const;
    void insertImageMarkup(const QString& markdown);
    void chooseImage();
    void pasteImage();
    void rememberPath(const QString& path, bool directory);
    void rebuildRecentMenu(bool directory);
    void openRecent(const QString& path, bool directory);
    void restoreSettings();
    void setPreviewOnLeft(bool previewOnLeft);
    void updatePreview();
    void updateStatus();
    void updateDocumentStatistics();
    void showAbout();
    void documentChanged();
    bool maybeSave();
    bool saveDocument(bool saveAs = false);
    void chooseDocument();
    void chooseWorkspace();
    void activateTreeDocument(const QModelIndex& index);
    void restoreTreeState();
    void selectActiveDocument();
    void newDocument();
    void showSearch();
    void findText(bool backwards = false);
    void showReplace();
    void replaceNext();
    void replaceAll();
    void showProjectSearch();
    TextSearch::Query searchQuery() const;
    void locateSource(const QString& path, int position, int length, const QByteArray& expectedHash);
    void goToLine();
    void chooseExport();
    void printDocument(bool preview);

    QSettings& m_settings;
    DocumentManager* m_documents;
    DocumentSession* m_session;
    DocumentRecovery* m_recovery;
    MarkdownEditor* m_editor;
    MarkdownPreview* m_preview;
    QSplitter* m_documentSplitter;
    QTreeView* m_tree;
    WorkspaceController* m_workspace;
    ExportService* m_export;
    QProgressDialog* m_exportProgress = nullptr;
    QTimer* m_previewTimer;
    QTimer* m_statisticsTimer;
    QLabel* m_statisticsLabel;
    QLabel* m_positionLabel;
    QLabel* m_encodingLabel;
    QWidget* m_searchBar;
    QLineEdit* m_searchInput;
    QTabBar* m_tabs;
    DocumentChangesBar* m_changes;
    DocumentNavigation* m_navigation = nullptr;
    bool m_switchingDocument = false;
    bool m_restorePreviewView = false;
    QString m_lastEditorSource;
    QWidget* m_replaceRow = nullptr;
    QLineEdit* m_replaceInput = nullptr;
    QCheckBox* m_searchCase = nullptr;
    QCheckBox* m_searchWords = nullptr;
    QAction* m_projectSearchAction = nullptr;
    QAction* m_modeActions[3]{};
    QAction* m_swapPanelsAction = nullptr;
    QAction* m_undoAction = nullptr;
    QAction* m_redoAction = nullptr;
    QAction* m_moveUpAction = nullptr;
    QAction* m_moveDownAction = nullptr;
    QAction* m_exportAction = nullptr;
    QAction* m_printAction = nullptr;
    QAction* m_printPreviewAction = nullptr;
    QAction* m_closeDocumentAction = nullptr;
    QAction* m_closeWorkspaceAction = nullptr;
    QMenu* m_recentFilesMenu = nullptr;
    QMenu* m_recentDirectoriesMenu = nullptr;
    QMenu* m_formatMenu = nullptr;
    QMenu* m_insertMenu = nullptr;
    QAction* m_insertImageFileAction = nullptr;
    QAction* m_insertClipboardImageAction = nullptr;
    QToolBar* m_formatToolBar = nullptr;
    DisplayMode m_mode = DisplayMode::Split;
    bool m_previewOnLeft = false;
    QByteArray m_splitState;
    bool m_previewDirty = true;
    bool m_restoringTree = false;
    bool m_closeAfterExport = false;
    bool m_printing = false;
};
