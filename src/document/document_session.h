#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

class QTextDocument;

class DocumentSession : public QObject {
    Q_OBJECT

public:
    enum class SaveResult { Saved, Conflict, Error };

    struct Snapshot {
        QString filePath;
        QString text;
        QByteArray originalBytes;
        QString lineEnding = QStringLiteral("\n");
        bool hasBom = false;
    };

    explicit DocumentSession(QObject* parent = nullptr);
    QTextDocument* document() const;
    QString filePath() const;
    QString sourceText() const;
    QString encodingDescription() const;
    bool isModified() const;
    Snapshot snapshot() const;
    static bool validateSnapshot(const Snapshot& snapshot, QString* error = nullptr);
    bool restoreSnapshot(const Snapshot& snapshot, QString* error = nullptr);

    void newDocument();
    bool openFile(const QString& path, QString* error = nullptr);
    bool relocateFile(const QString& path);
    SaveResult saveFile(const QString& path = {}, bool overwriteExternal = false,
                        QString* error = nullptr);

signals:
    void aboutToReplace();
    void filePathChanged(const QString& path);

private:
    QTextDocument* m_document;
    QString m_filePath;
    QString m_lineEnding = QStringLiteral("\n");
    bool m_hasBom = false;
    QByteArray m_diskHash;
    QByteArray m_originalBytes;
    QString m_originalText;
};
