#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

class QTextDocument;

class DocumentSession : public QObject {
    Q_OBJECT

public:
    enum class SaveResult { Saved, Conflict, Error };

    explicit DocumentSession(QObject* parent = nullptr);
    QTextDocument* document() const;
    QString filePath() const;
    QString sourceText() const;
    QString encodingDescription() const;
    bool isModified() const;

    void newDocument();
    bool openFile(const QString& path, QString* error = nullptr);
    bool relocateFile(const QString& path);
    SaveResult saveFile(const QString& path = {}, bool overwriteExternal = false,
                        QString* error = nullptr);

signals:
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
