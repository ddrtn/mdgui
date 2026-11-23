#pragma once

#include <QObject>
#include <QByteArray>
#include <QString>

class QMainWindow;
class QTreeView;
class WorkspaceController;
class DocumentSession;

class WorkspaceActions : public QObject {
    Q_OBJECT
public:
    WorkspaceActions(QMainWindow* window, QTreeView* tree, WorkspaceController* workspace,
                     DocumentSession* document);
signals:
    void sourceRequested(const QString& path, int position, int length, const QByteArray& sourceHash);
private:
    void create(bool directory);
    void move(bool rename);
    void error(const QString& message);
    void checkAttachments(bool project);
    QMainWindow* m_window;
    QTreeView* m_tree;
    WorkspaceController* m_workspace;
    DocumentSession* m_document;
};
