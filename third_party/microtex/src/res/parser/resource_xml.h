#pragma once

// MDGUI: XML metadata and fonts are shipped together in Qt resources.
#include <QFile>
#include <tinyxml2.h>

namespace tex {
inline tinyxml2::XMLError loadResourceXml(tinyxml2::XMLDocument& doc, const std::string& path)
{
    QFile file(QString::fromStdString(path));
    if (!file.open(QIODevice::ReadOnly)) { return tinyxml2::XML_ERROR_FILE_NOT_FOUND; }
    const auto bytes = file.readAll();
    return doc.Parse(bytes.constData(), static_cast<size_t>(bytes.size()));
}
} // namespace tex
