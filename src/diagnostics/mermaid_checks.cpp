#include "mermaid_checks.h"
#include "preview/mermaid_renderer.h"
#include <QCryptographicHash>
#include <QImage>
#include <QObject>
#include <QPainter>
#include <QSvgRenderer>
#include <cmath>

ToolSpec MermaidChecks::request(const QString& program)
{
    return {QObject::tr("Mermaid: встроенная диаграмма"), program,
        {"-i", "-", "-e", "svg", "-t", "neutral"}, ToolCheck::Mermaid,
        QStringLiteral("flowchart TD\n a[\"Проверка\"] --> b[\"Mermaid\"]\n").toUtf8(), 128 * 1024};
}
QString MermaidChecks::svgError(const QByteArray& svg)
{
    const auto error = MermaidRenderer::validateSvg(svg);
    if (!error.isEmpty()) { return error; }
    QSvgRenderer renderer(svg);
    if (!renderer.isValid()) { return QObject::tr("Qt не смог загрузить SVG образца."); }
    const auto box = renderer.viewBoxF();
    if (!std::isfinite(box.x()) || !std::isfinite(box.y()) || !std::isfinite(box.width())
        || !std::isfinite(box.height()) || box.width() <= 0 || box.height() <= 0
        || box.width() > 4096 || box.height() > 4096) {
        return QObject::tr("Некорректный или слишком большой размер SVG встроенного образца.");
    }
    QImage image(128, 128, QImage::Format_ARGB32_Premultiplied); image.fill(Qt::transparent);
    { QPainter painter(&image); renderer.render(&painter); }
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) != 0) { return {}; }
        }
    }
    return QObject::tr("SVG загрузился, но встроенный образец не оставил видимых пикселей.");
}
QString MermaidChecks::summary(const QList<ToolResult>& results)
{
    for (const auto& result : results) {
        if (result.tool.check != ToolCheck::Mermaid) { continue; }
        if (!result.success) { return QObject::tr("\nMermaid: отображение образца не подтверждено — %1\n").arg(result.status); }
        return QObject::tr("\nMermaid: SVG встроенного образца проверен и отрисован Qt. "
            "Другие диаграммы и внешние читалки требуют отдельной проверки.\nSHA-256 SVG: %1\n")
            .arg(QString::fromLatin1(QCryptographicHash::hash(result.output.toUtf8(), QCryptographicHash::Sha256).toHex()));
    }
    return {};
}
