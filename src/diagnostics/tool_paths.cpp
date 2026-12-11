#include "tool_paths.h"
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QObject>

ToolPaths ToolPaths::read(QSettings& settings)
{
    return {settings.value("tools/pandoc").toString(), settings.value("tools/pdfEngine").toString(),
        settings.value("tools/mermaid").toString()};
}
QString ToolPaths::validate() const
{
    for (const auto& path : {pandoc, pdfEngine, mermaid}) {
        if (path.isEmpty()) { continue; }
        const QFileInfo file(path);
        if (!file.isAbsolute() || !file.isFile() || !file.isExecutable()) {
            return QObject::tr("Укажите абсолютный путь к исполняемому файлу: %1").arg(path);
        }
    }
    if (!pdfEngine.isEmpty() && QFileInfo(pdfEngine).baseName() != "xelatex"
        && QFileInfo(pdfEngine).baseName() != "typst") {
        return QObject::tr("PDF-движок должен называться xelatex или typst (в Windows — с .exe).");
    }
    return {};
}
bool ToolPaths::save(QSettings& settings) const
{
    const QStringList keys = {"tools/pandoc", "tools/pdfEngine", "tools/mermaid"};
    const QStringList values = {pandoc, pdfEngine, mermaid};
    QList<QVariant> previous;
    for (const auto& key : keys) { previous.append(settings.value(key)); }
    for (int i = 0; i < keys.size(); ++i) { settings.setValue(keys[i], values[i]); }
    settings.sync();
    if (settings.status() == QSettings::NoError) { return true; }
    for (int i = 0; i < keys.size(); ++i) {
        if (previous[i].isValid()) { settings.setValue(keys[i], previous[i]); }
        else { settings.remove(keys[i]); }
    }
    return false;
}
QString ToolPaths::resolvedPandoc() const
{
    return pandoc.isEmpty() ? QStandardPaths::findExecutable("pandoc") : pandoc;
}
QString ToolPaths::resolvedPdfEngine() const
{
    if (!pdfEngine.isEmpty()) { return pdfEngine; }
    const auto typst = QStandardPaths::findExecutable("typst");
    return typst.isEmpty() ? QStandardPaths::findExecutable("xelatex") : typst;
}
