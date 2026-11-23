#pragma once

#include "workspace/attachment_check.h"

#include <QDialog>
#include <QPointer>

class DocumentSession;
class DocumentManager;
class WorkspaceController;
class QLabel;
class QTreeWidget;
class QPushButton;
class ProjectJob;
class QProgressBar;

class AttachmentDialog : public QDialog {
    Q_OBJECT
public:
    AttachmentDialog(DocumentSession* document, WorkspaceController* workspace, bool project,
                     QWidget* parent = nullptr, DocumentManager* documents = nullptr);
    ~AttachmentDialog() override;
    bool isScanning() const;

signals:
    void sourceRequested(const QString& path, int position, int length, const QByteArray& sourceHash);
    void scanFinished();

private:
    void refresh();
    void locate();
    void display(const QString& base);
    DocumentSession* m_document;
    DocumentManager* m_documents;
    WorkspaceController* m_workspace;
    bool m_project;
    AttachmentCheck::Report m_report;
    QLabel* m_status;
    QTreeWidget* m_results;
    QPushButton* m_locate;
    QPushButton* m_refresh;
    QPushButton* m_cancel;
    QProgressBar* m_progress;
    QPointer<ProjectJob> m_job;
    bool m_cancelled = false;
};
