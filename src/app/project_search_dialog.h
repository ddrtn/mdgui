#pragma once

#include "workspace/project_search.h"
#include <QDialog>
#include <QPointer>

class DocumentSession;
class DocumentManager;
class WorkspaceController;
class ProjectJob;
class QLineEdit;
class QCheckBox;
class QLabel;
class QTreeWidget;
class QPushButton;
class QProgressBar;

class ProjectSearchDialog : public QDialog {
    Q_OBJECT
public:
    ProjectSearchDialog(WorkspaceController* workspace, DocumentSession* document,
                        const TextSearch::Query& initial, QWidget* parent, DocumentManager* documents = nullptr);
    ~ProjectSearchDialog() override;
    bool isSearching() const;
signals:
    void sourceRequested(const QString& path, int start, int length, const QByteArray& hash);
    void searchFinished();
private:
    void search();
    void locate();
    DocumentSession* m_document;
    DocumentManager* m_documents;
    WorkspaceController* m_workspace;
    ProjectSearch::Report m_report;
    QPointer<ProjectJob> m_job;
    QLineEdit* m_query;
    QCheckBox* m_case;
    QCheckBox* m_words;
    QLabel* m_status;
    QTreeWidget* m_table;
    QPushButton* m_search;
    QPushButton* m_cancel;
    QPushButton* m_locate;
    QProgressBar* m_progress;
    bool m_cancelled = false;
    QString m_root;
};
