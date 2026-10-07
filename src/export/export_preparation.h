#pragma once

#include <QThread>
#include <QStringList>

struct DiagramOptions {
    bool dark = false;
    int dpi = 150;
    double maximumWidthMm = 160;
    bool keepSourceOnError = false;
};

struct PreparedExport {
    QString markdown;
    QString error;
    QStringList warnings;
};

// Owns its renderer and temporary resources; no GUI work is performed here.
class ExportPreparation : public QThread {
public:
    ExportPreparation(QString source, QString directory, bool vector,
                      QString program, DiagramOptions options);
    PreparedExport result;

protected:
    void run() override;

private:
    QString m_source;
    QString m_directory;
    bool m_vector;
    QString m_program;
    DiagramOptions m_options;
};
