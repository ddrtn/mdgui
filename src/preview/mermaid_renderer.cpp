#include "mermaid_renderer.h"
#include "svg_text.h"
#include "svg_routes.h"
#include "svg_groups.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSet>
#include <QTemporaryFile>
#include <QXmlStreamReader>

#ifdef Q_OS_LINUX
#include <sys/resource.h>
#endif

namespace {
bool unsafeStyle(const QString& style)
{
    if (style.contains(QStringLiteral("@import"), Qt::CaseInsensitive)
        || style.contains(QStringLiteral("expression("), Qt::CaseInsensitive)) {
        return true;
    }
    static const QRegularExpression urls(QStringLiteral("url\\s*\\(([^)]*)\\)"),
                                         QRegularExpression::CaseInsensitiveOption);
    auto matches = urls.globalMatch(style);
    while (matches.hasNext()) {
        QString value = matches.next().captured(1).trimmed();
        if (value.startsWith(QLatin1Char('\'')) || value.startsWith(QLatin1Char('"'))) {
            value = value.mid(1);
        }
        if (!value.startsWith(QLatin1Char('#'))) {
            return true;
        }
    }
    return false;
}
} // namespace

QString MermaidRenderer::findProgram()
{
    const QString override = qEnvironmentVariable("MDGUI_MERMAID_RENDERER");
    if (!override.isEmpty()) {
        // An explicitly configured missing binary must not silently select another one.
        return QFileInfo(override).isAbsolute() ? override : QStandardPaths::findExecutable(override);
    }
    const QDir directory(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
    const QString rendererName = QStringLiteral("mmdr.exe");
#else
    const QString rendererName = QStringLiteral("mmdr");
#endif
    for (const QString& path : {directory.filePath(rendererName),
                              directory.filePath(QStringLiteral(MDGUI_MERMAID_RELATIVE_PATH))}) {
        if (QFileInfo(path).isExecutable() && QFileInfo(path).isFile()) {
            return path;
        }
    }
    return QStandardPaths::findExecutable(QStringLiteral("mmdr"));
}

MermaidResult MermaidRenderer::render(const QString& source, const QString& program, bool dark,
                                     const std::function<bool()>& cancelled)
{
    if (cancelled()) {
        return {};
    }
    const QByteArray input = source.toUtf8();
    if (input.size() > 64 * 1024 || source.count(QLatin1Char('\n')) > 500) {
        return {{}, QStringLiteral("Mermaid: превышен лимит 64 КиБ или 500 строк.")};
    }
    const QFileInfo executable(program);
    if (program.isEmpty() || !executable.isFile() || !executable.isExecutable()) {
        return {{}, QStringLiteral("Mermaid: обработчик mmdr не найден. Установите mermaid-rs-renderer или задайте MDGUI_MERMAID_RENDERER.")};
    }
    if (!m_directory.isValid()) {
        return {{}, QStringLiteral("Mermaid: не удалось создать временный каталог.")};
    }
    const QByteArray key = QCryptographicHash::hash(input + program.toUtf8()
        + QByteArray::number(executable.lastModified().toMSecsSinceEpoch())
        + (dark ? "dark" : "neutral"), QCryptographicHash::Sha256);
    if (const auto* cached = m_cache.object(key)) {
        return {*cached, {}};
    }
    QProcess process;
    process.setProgram(program);
    process.setArguments({QStringLiteral("-i"), QStringLiteral("-"), QStringLiteral("-e"),
        QStringLiteral("svg"), QStringLiteral("-t"),
        dark ? QStringLiteral("dark") : QStringLiteral("neutral")});
    QTemporaryFile layoutFile(m_directory.filePath(QStringLiteral("layout-XXXXXX.json")));
    static const QRegularExpression flowchart(QStringLiteral("\\A\\s*(?:flowchart|graph)\\b"));
    static const QRegularExpression subgraph(QStringLiteral("^\\s*subgraph\\b"),
                                            QRegularExpression::MultilineOption);
    auto groups = subgraph.globalMatch(source);
    int groupCount = 0;
    while (groups.hasNext() && groupCount < 2) {
        groups.next();
        ++groupCount;
    }
    if (flowchart.match(source).hasMatch() && groupCount >= 2 && layoutFile.open()) {
        layoutFile.close();
        auto arguments = process.arguments();
        arguments.append({QStringLiteral("--dumpLayout"), layoutFile.fileName()});
        process.setArguments(arguments);
    }
    process.setWorkingDirectory(m_directory.path());
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("XDG_CACHE_HOME"), m_directory.path());
    environment.insert(QStringLiteral("RAYON_NUM_THREADS"), QStringLiteral("1"));
    process.setProcessEnvironment(environment);
#ifdef Q_OS_LINUX
    process.setChildProcessModifier([] {
        // Only async-signal-safe system calls in the post-fork child.
        const rlimit memory{256 * 1024 * 1024, 256 * 1024 * 1024};
        const rlimit cpu{8, 8};
        const rlimit core{0, 0};
        const rlimit files{8 * 1024 * 1024, 8 * 1024 * 1024};
        setrlimit(RLIMIT_AS, &memory);
        setrlimit(RLIMIT_CPU, &cpu);
        setrlimit(RLIMIT_CORE, &core);
        setrlimit(RLIMIT_FSIZE, &files);
    });
#endif
    process.start();
    if (!process.waitForStarted(1000)) {
        return {{}, QStringLiteral("Mermaid: не удалось запустить mmdr: %1").arg(process.errorString())};
    }
    process.write(input);
    process.closeWriteChannel();
    QElapsedTimer timer;
    timer.start();
    QByteArray svg;
    QByteArray errors;
    while (process.state() != QProcess::NotRunning) {
        process.waitForFinished(25);
        svg += process.readAllStandardOutput();
        errors += process.readAllStandardError();
        const bool stopped = cancelled();
        if (stopped || timer.elapsed() > 10000 || svg.size() > 4 * 1024 * 1024
            || errors.size() > 64 * 1024) {
            process.kill();
            process.waitForFinished(1000);
            if (stopped) {
                return {};
            }
            return {{}, QStringLiteral("Mermaid: превышено время обработки (10 с) или лимит вывода.")};
        }
    }
    svg += process.readAllStandardOutput();
    errors += process.readAllStandardError();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        return {{}, QStringLiteral("Mermaid: ошибка mmdr. %1")
            .arg(QString::fromUtf8(errors.left(2048)).trimmed())};
    }
    if (const auto error = validateSvg(svg); !error.isEmpty()) { return {{}, error}; }
    svg = SvgText::normalizeLines(svg);
    if (flowchart.match(source).hasMatch()) {
        svg = SvgRoutes::straightenBranchStubs(svg);
    }
    static const QRegularExpression stateDiagram(QStringLiteral("\\A\\s*stateDiagram(?:-v2)?\\b"));
    if (stateDiagram.match(source).hasMatch()) {
        svg = SvgText::separateStateLoopLabels(svg);
    }
    if (!layoutFile.fileName().isEmpty() && QFileInfo(layoutFile.fileName()).size() <= 4 * 1024 * 1024) {
        QFile layout(layoutFile.fileName());
        if (layout.open(QIODevice::ReadOnly)) {
            svg = SvgGroups::reserveOuterHeading(svg, layout.read(4 * 1024 * 1024 + 1));
        }
    }
    if (svg.size() > 4 * 1024 * 1024) {
        return {{}, QStringLiteral("Mermaid: слишком большой нормализованный SVG.")};
    }
    m_cache.insert(key, new QByteArray(svg), static_cast<int>(svg.size()));
    return {svg, {}};
}

QString MermaidRenderer::validateSvg(const QByteArray& svg)
{
    // No script, HTML, bitmap/file resources or external references enter the document.
    if (svg.size() > 4 * 1024 * 1024 || svg.contains("<!DOCTYPE") || svg.contains("<!ENTITY")) {
        return QStringLiteral("Mermaid: небезопасный или слишком большой SVG.");
    }
    QXmlStreamReader xml(svg);
    bool root = false;
    static const QSet<QString> allowedElements{
        "svg", "g", "path", "rect", "text", "tspan", "defs", "marker", "polygon",
        "polyline", "line", "circle", "ellipse", "lineargradient", "radialgradient",
        "stop", "clippath", "style", "title", "desc"};
    int depth = 0;
    bool inStyle = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement()) {
            if (xml.name().compare(QStringLiteral("style"), Qt::CaseInsensitive) == 0) {
                inStyle = false;
            }
            --depth;
        }
        if ((xml.isCharacters() && inStyle && unsafeStyle(xml.text().toString()))
            || xml.isProcessingInstruction()) {
            return QStringLiteral("Mermaid: активное содержимое SVG запрещено.");
        }
        if (!xml.isStartElement()) {
            continue;
        }
        const QString name = xml.name().toString().toLower();
        inStyle = name == QStringLiteral("style");
        if (!root && name != "svg") {
            return QStringLiteral("Mermaid: обработчик не вернул SVG.");
        }
        root = true;
        if (++depth > 64 || !allowedElements.contains(name)) {
            return QStringLiteral("Mermaid: внешние ресурсы и активное содержимое SVG запрещены.");
        }
        for (const auto& attribute : xml.attributes()) {
            const QString attributeName = attribute.name().toString().toLower();
            if (attributeName.startsWith(QStringLiteral("on"))
                || (attributeName == "href" && !attribute.value().startsWith(QLatin1Char('#')))
                || unsafeStyle(attribute.value().toString())) {
                return QStringLiteral("Mermaid: небезопасная ссылка или обработчик в SVG.");
            }
        }
    }
    if (!root || xml.hasError()) {
        return QStringLiteral("Mermaid: некорректный SVG: %1").arg(xml.errorString());
    }
    return {};
}
