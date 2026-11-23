#pragma once

#include <QByteArray>
#include <QMap>
#include <QList>
#include <QString>
#include "project_files.h"

class DocumentSession;

namespace AttachmentCheck {
struct Limits {
    int files = 2000;
    qint64 bytesPerFile = 4 * 1024 * 1024;
    qint64 totalBytes = 16 * 1024 * 1024;
    int issues = 1000;
};
struct Issue {
    QString documentPath;
    int position = 0;
    int length = 0;
    int line = 1;
    QString address;
    QString targetPath;
    QString problem;
    QByteArray sourceHash;
};
struct Report {
    QList<Issue> issues;
    int checkedFiles = 0;
    bool complete = true;
    QString error;
    bool cancelled = false;
};

struct Request {
    QString root;
    QString activePath;
    QString activeText;
    bool project = false;
    Limits limits;
    QMap<QString, QString> openSources = {};
};
using Progress = std::function<void(const QString&, int)>;
Report run(const Request& request, const ProjectFiles::Cancel& cancelled = {}, const Progress& progress = {});

QByteArray sourceHash(const QString& text);
Report document(const DocumentSession& document, const Limits& limits = {});
Report project(const QString& root, const DocumentSession* active = nullptr, const Limits& limits = {});
} // namespace AttachmentCheck
