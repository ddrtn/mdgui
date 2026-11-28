#pragma once

#include "export/export_service.h"
#include <QPageLayout>
#include <functional>
#include <memory>

class QPrinter;
class QTextDocument;

namespace DocumentPrinting {
QPageLayout pageLayout(const PageOptions& options);
// Uses the same formula/diagram preparation as PDF export; no converter is required.
class Preparation : public ExportPreparation {
public:
    Preparation(const QString& source, QString sourcePath, const QString& directory,
                ExportOptions options, QString mermaidProgram = {});
    std::unique_ptr<QTextDocument> document;
protected:
    void run() override;
private:
    QString m_sourcePath;
    ExportOptions m_options;
};
// Reflows for the actual printer, honours page range/order and driver copy support.
// PDF output is published atomically only after successful painting.
// Preview records all pages in the Qt preview engine without publishing a file.
bool paint(QTextDocument& document, QPrinter& printer, QString* error = nullptr,
           const std::function<bool()>& cancelled = {}, bool preview = false);
} // namespace DocumentPrinting
