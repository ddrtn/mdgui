#pragma once

#include "workspace/link_rewrite.h"
#include <QDialog>
#include <QPointer>

class DocumentSession;
class DocumentManager;
class WorkspaceController;
class ProjectJob;
class QLineEdit;
class QLabel;
class QPushButton;
class QTreeWidget;
class QProgressBar;

class LinkRewriteDialog : public QDialog {
    Q_OBJECT
public:
    LinkRewriteDialog(WorkspaceController* workspace, DocumentSession* document,
                      const QString& journals, bool recovery, QWidget* parent, DocumentManager* documents = nullptr);
    ~LinkRewriteDialog() override;
    bool isBusy() const;
protected:
    void closeEvent(QCloseEvent* event) override;
private:
    void prepare();
    void apply();
    void restore();
    void refreshRecovery();
    void invalidate();
    void finished();
    void progress(const QString& path, int count);
    WorkspaceController* m_workspace;
    DocumentSession* m_document;
    DocumentManager* m_documents;
    QString m_journals;
    bool m_recovery;
    bool m_writing = false;
    bool m_closeWhenDone = false;
    bool m_prepared = false;
    bool m_cancelRequested = false;
    bool m_blocked = true;
    QPointer<ProjectJob> m_job;
    LinkRewrite::Plan m_plan;
    QList<LinkRewrite::Pending> m_pending;
    QLineEdit* m_old;
    QLineEdit* m_new;
    QLabel* m_status;
    QTreeWidget* m_table;
    QPushButton* m_prepare;
    QPushButton* m_apply;
    QPushButton* m_cancel;
    QProgressBar* m_progress;
};
