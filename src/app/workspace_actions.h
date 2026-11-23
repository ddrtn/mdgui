#pragma once

#include <QObject>
#include <QByteArray>
#include <QString>

class QMainWindow;
class QTreeView;
class WorkspaceController;
class DocumentSession;
class DocumentManager;

class WorkspaceActions : public QObject {
    Q_OBJECT
public:
    WorkspaceActions(QMainWindow* window, QTreeView* tree, WorkspaceController* workspace,
                     DocumentSession* document, const QString& journals = {}, DocumentManager* documents = nullptr);
signals:
    void sourceRequested(const QString& path, int position, int length, const QByteArray& sourceHash);
private:
    void create(bool directory);
    void move(bool rename);
    void error(const QString& message);
    void checkAttachments(bool project);
    void rewriteLinks(bool recovery);
    void replaceText();
    QMainWindow* m_window;
    QTreeView* m_tree;
    WorkspaceController* m_workspace;
    DocumentSession* m_document;
    DocumentManager* m_documents;
    QString m_journals;
    QString m_lastSource;
    QString m_lastTarget;
    QString m_lastRoot;
};
