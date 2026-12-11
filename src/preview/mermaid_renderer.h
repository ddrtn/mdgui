#pragma once

#include <QByteArray>
#include <QCache>
#include <QString>
#include <QTemporaryDir>
#include <functional>

struct MermaidResult {
    QByteArray svg;
    QString error;
};

// Each instance is owned exclusively by one preview/export worker, never the GUI.
class MermaidRenderer {
public:
    MermaidResult render(const QString& source, const QString& program, bool dark,
                         const std::function<bool()>& cancelled);
    static QString findProgram();
    // Shared SVG boundary for normal rendering and diagnostic samples.
    static QString validateSvg(const QByteArray& svg);

private:
    QTemporaryDir m_directory;
    QCache<QByteArray, QByteArray> m_cache{8 * 1024 * 1024};
};
