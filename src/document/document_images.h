#pragma once

#include <QString>

class QImage;

namespace DocumentImages {
struct Result {
    QString filePath;
    QString markdown;
    QString error;
};

// Import into workspace/images, or document-directory/images without a workspace.
// Failures leave existing files intact and return no Markdown to insert.
Result importFile(const QString& source, const QString& documentPath,
                  const QString& workspaceRoot = {}, const QString& description = {});
Result importImage(const QImage& image, const QString& documentPath,
                   const QString& workspaceRoot = {}, const QString& description = {});
} // namespace DocumentImages
