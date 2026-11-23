#pragma once

#include "workspace/project_replace.h"
#include <QDialog>
#include <QPointer>

class DocumentSession;
class DocumentManager;
class WorkspaceController;
class ProjectJob;
class QLineEdit;
class QCheckBox;
class QLabel;
class QPushButton;
class QTreeWidget;
class QProgressBar;

class ProjectReplaceDialog : public QDialog {
    Q_OBJECT
public:
    ProjectReplaceDialog(WorkspaceController* workspace, DocumentSession* document,
                         const QString& journals, QWidget* parent, DocumentManager* documents = nullptr);
    ~ProjectReplaceDialog() override;
    bool isBusy() const;
protected:
    void closeEvent(QCloseEvent* event) override;
private:
    void prepare();
    void apply();
    void invalidate();
    void finished();
    void progress(const QString& path, int count);
    WorkspaceController* m_workspace;
    DocumentSession* m_document;
    DocumentManager* m_documents;
    QString m_journals;
    ProjectReplace::Plan m_plan;
    QPointer<ProjectJob> m_job;
    QLineEdit* m_query;
    QLineEdit* m_replacement;
    QCheckBox* m_case;
    QCheckBox* m_words;
    QLabel* m_status;
    QTreeWidget* m_table;
    QPushButton* m_prepare;
    QPushButton* m_apply;
    QPushButton* m_cancel;
    QProgressBar* m_progress;
    bool m_prepared = false, m_blocked = true, m_writing = false;
    bool m_cancelRequested = false, m_closeWhenDone = false;
};
