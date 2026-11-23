#pragma once

#include "workspace/attachment_check.h"

#include <QDialog>

class DocumentSession;
class WorkspaceController;
class QLabel;
class QTreeWidget;
class QPushButton;

class AttachmentDialog : public QDialog {
    Q_OBJECT
public:
    AttachmentDialog(DocumentSession* document, WorkspaceController* workspace, bool project,
                     QWidget* parent = nullptr);

signals:
    void sourceRequested(const QString& path, int position, int length, const QByteArray& sourceHash);

private:
    void refresh();
    void locate();
    DocumentSession* m_document;
    WorkspaceController* m_workspace;
    bool m_project;
    AttachmentCheck::Report m_report;
    QLabel* m_status;
    QTreeWidget* m_results;
    QPushButton* m_locate;
};
