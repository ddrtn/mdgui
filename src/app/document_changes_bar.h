#pragma once

#include <QWidget>

class DocumentSession;
class DocumentRecovery;
class DocumentFileMonitor;
class MarkdownEditor;
class QLabel;
class QPushButton;

class DocumentChangesBar : public QWidget {
    Q_OBJECT
public:
    DocumentChangesBar(DocumentSession* session, DocumentRecovery* recovery,
                        MarkdownEditor* editor, QWidget* parent = nullptr,
                        DocumentFileMonitor* monitor = nullptr);
    void bind(DocumentSession* session, DocumentRecovery* recovery, DocumentFileMonitor* monitor);

signals:
    void notification(const QString& text);

private:
    void updateState();
    void compare();
    void reload();

    DocumentSession* m_session;
    DocumentRecovery* m_recovery;
    MarkdownEditor* m_editor;
    DocumentFileMonitor* m_monitor;
    QLabel* m_label;
    QPushButton* m_compare;
    QPushButton* m_reload;
};
