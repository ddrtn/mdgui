#pragma once

#include "document/text_search.h"
#include "project_files.h"
#include <QByteArray>
#include <QMap>

namespace ProjectSearch {
struct Limits {
    int files = 20000;
    qint64 bytesPerFile = 4 * 1024 * 1024;
    qint64 totalBytes = 256 * 1024 * 1024;
    int matches = 10000;
};
struct Request {
    QString root, activePath, activeText;
    TextSearch::Query query;
    Limits limits;
    QMap<QString, QString> openSources = {};
};
struct Match {
    QString path;
    int start = 0, length = 0, line = 1, column = 1;
    QString context;
    QByteArray sourceHash;
};
struct Report {
    QList<Match> matches;
    int checkedFiles = 0;
    bool complete = true, cancelled = false;
    QString error;
};
using Progress = std::function<void(const QString&, int)>;
Report run(const Request& request, const ProjectFiles::Cancel& cancelled = {}, const Progress& progress = {});
} // namespace ProjectSearch
