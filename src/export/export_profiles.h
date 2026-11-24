#pragma once

#include "export_service.h"
#include <QList>

class QSettings;

// Only reusable presentation settings are serialized; document metadata, paths,
// converter programs and overwrite permissions never belong to a profile.
struct ExportProfile {
    QString name;
    ExportService::Format format = ExportService::Format::Pdf;
    ExportOptions options;
};

class ExportProfiles {
public:
    static QList<ExportProfile> load(QSettings& settings, QString* error = nullptr);
    static bool save(QSettings& settings, const ExportProfile& profile, bool replace,
                     QString* error = nullptr);
    static bool rename(QSettings& settings, const QString& name, const QString& newName,
                       QString* error = nullptr);
    static bool remove(QSettings& settings, const QString& name, QString* error = nullptr);
};
