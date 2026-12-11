#include "export_service.h"
#include "html_styles.h"
#include "latex_styles.h"
#include "odt_styles.h"
#include "preview/mermaid_renderer.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <csignal>
#include <unistd.h>
#endif

#ifdef Q_OS_WIN
// Pandoc receives stdin only after it has joined the job, so its PDF engine
// inherits the job too. Closing the handle also cleans up orphaned converters.
class WindowsExportJob {
public:
    WindowsExportJob() : m_handle(CreateJobObjectW(nullptr, nullptr))
    {
        if (m_handle) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(m_handle, JobObjectExtendedLimitInformation,
                                         &limits, sizeof(limits))) {
                CloseHandle(m_handle);
                m_handle = nullptr;
            }
        }
    }
    ~WindowsExportJob() { if (m_handle) CloseHandle(m_handle); }
    bool attach(qint64 processId)
    {
        if (!m_handle) return false;
        const HANDLE process = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE,
                                           FALSE, static_cast<DWORD>(processId));
        if (!process) return false;
        const bool assigned = AssignProcessToJobObject(m_handle, process) != FALSE;
        CloseHandle(process);
        return assigned;
    }
    void kill() { if (m_handle) TerminateJobObject(m_handle, 1); }

private:
    HANDLE m_handle = nullptr;
};
#endif

// Keep the embedded filter linked even though mdgui_core is a static library.
static void initializeExportFilters()
{
    Q_INIT_RESOURCE(export_filters);
}

namespace {
#ifdef Q_OS_WIN
constexpr int forceStopSignal = 1;
constexpr int gracefulStopSignal = 0;
#else
constexpr int forceStopSignal = SIGKILL;
constexpr int gracefulStopSignal = SIGTERM;
#endif
void errorText(QString* error, const QString& text)
{
    if (error) {
        *error = text;
    }
}

bool fileHash(const QString& path, QByteArray* result)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file) || file.error() != QFileDevice::NoError) {
        return false;
    }
    *result = hash.result();
    return true;
}
} // namespace

ExportService::ExportService(QObject* parent, QString pandoc, QString pdfEngine)
    : QObject(parent), m_pandoc(std::move(pandoc)), m_pdfEngine(std::move(pdfEngine))
{
    static const bool filtersInitialized = [] { initializeExportFilters(); return true; }();
    Q_UNUSED(filtersInitialized);
    if (m_pandoc.isEmpty()) {
        m_pandoc = QStandardPaths::findExecutable(QStringLiteral("pandoc"));
    }
    if (m_pdfEngine.isEmpty()) {
        m_pdfEngine = QStandardPaths::findExecutable(QStringLiteral("typst"));
        if (m_pdfEngine.isEmpty()) {
            m_pdfEngine = QStandardPaths::findExecutable(QStringLiteral("xelatex"));
        }
    }
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    // A dedicated process group lets cancellation stop Pandoc and its PDF engine together.
#ifndef Q_OS_WIN
    m_process.setChildProcessModifier([] {
        if (::setsid() < 0) {
            constexpr char message[] = "Could not create a converter process group\n";
            ::write(STDERR_FILENO, message, sizeof(message) - 1);
            ::_exit(126);
        }
    });
#endif
    m_killTimer.setSingleShot(true);
    m_killTimer.setInterval(1500);
    connect(&m_killTimer, &QTimer::timeout, this, [this] {
        killProcessGroup(forceStopSignal);
        m_process.kill();
    });
    connect(&m_process, &QProcess::started, this, [this] {
        m_processGroup = m_process.processId();
#ifdef Q_OS_WIN
        m_windowsJob = std::make_unique<WindowsExportJob>();
        if (!m_windowsJob->attach(m_processGroup)) {
            m_log = tr("Windows: не удалось создать изолированное задание конвертера.").toUtf8();
            m_process.kill();
            return;
        }
#endif
        if (m_cancelled) {
            cancel();
            return;
        }
        m_process.write(m_source);
        m_process.closeWriteChannel();
        m_source.clear();
    });
    connect(&m_process, &QProcess::readyRead, this, [this] {
        constexpr int maximumLog = 1024 * 1024;
        const QByteArray chunk = m_process.readAll();
        m_log.append(chunk.left(qMax(0, maximumLog - static_cast<int>(m_log.size()))));
    });
    connect(&m_process, &QProcess::finished, this, &ExportService::processFinished);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            complete(false, tr("Не удалось запустить конвертер: %1").arg(m_process.errorString()));
        }
    });
}

ExportService::~ExportService()
{
    if (m_mathmlWorker) {
        m_mathmlWorker->disconnect(this);
        m_mathmlWorker->requestInterruption();
        m_mathmlWorker->wait();
    }
    if (m_odtStyles) {
        m_odtStyles->disconnect(this);
        m_odtStyles->requestInterruption();
        m_odtStyles->wait();
    }
    if (m_preparation) {
        m_preparation->disconnect(this);
        m_preparation->requestInterruption();
        m_preparation->wait();
    }
    if (m_process.state() != QProcess::NotRunning) {
        m_process.blockSignals(true);
        if (m_process.state() == QProcess::Starting) {
            m_process.waitForStarted(1500);
            m_processGroup = m_process.processId();
        }
        killProcessGroup(forceStopSignal);
        m_process.kill();
        m_process.waitForFinished(1500);
    }
}

bool ExportService::isBusy() const { return m_busy; }
bool ExportService::wasCancelled() const { return m_cancelled; }
QString ExportService::pdfEngine() const { return m_pdfEngine; }
QString ExportService::pandocProgram() const { return m_pandoc; }
bool ExportService::setPrograms(const QString& pandoc, const QString& pdfEngine, const QString& mermaid)
{
    if (m_busy) { return false; }
    m_pandoc = pandoc; m_pdfEngine = pdfEngine; m_mermaidProgram = mermaid;
    return true;
}
QStringList ExportService::warnings() const { return m_warnings; }
bool ExportService::isAvailable(Format format) const
{
    return QFileInfo(m_pandoc).isFile() && QFileInfo(m_pandoc).isExecutable()
           && (format != Format::Pdf || (QFileInfo(m_pdfEngine).isFile()
                                         && QFileInfo(m_pdfEngine).isExecutable()));
}

QString ExportService::extension(Format format)
{
    switch (format) {
    case Format::Pdf: return QStringLiteral("pdf");
    case Format::Odt: return QStringLiteral("odt");
    case Format::Html: return QStringLiteral("html");
    case Format::Epub: return QStringLiteral("epub");
    case Format::Fb2: return QStringLiteral("fb2");
    }
    return {};
}

bool ExportService::start(const QString& source, const QString& sourcePath, const QString& target,
                          Format format, const ExportOptions& options, QString* error)
{
    if (m_busy) {
        errorText(error, tr("Предыдущий экспорт ещё выполняется."));
        return false;
    }
    if (!options.paragraph.isValid(error)) {
        return false;
    }
    const bool latexParagraphs = format == Format::Pdf
        && QFileInfo(m_pdfEngine).baseName() == QStringLiteral("xelatex");
    if (!options.pdfText.isValid(error)) {
        return false;
    }
    if (options.pdfText.size != PdfTextOptions::Size::Default && !latexParagraphs) {
        errorText(error, tr("Кегль поддерживается только PDF/XeLaTeX. "
                           "Для других форматов/движков используйте стандартный размер."));
        return false;
    }
    const bool epubParagraphs = format == Format::Epub && options.paragraph.enabled;
    if (!options.epubText.isValid(error)) { return false; }
    if (options.epubText.enabled && format != Format::Epub) {
        errorText(error, tr("Профиль шрифта обычных абзацев EPUB поддерживается только EPUB."));
        return false;
    }
    const bool epubText = format == Format::Epub && options.epubText.enabled;
    if (!options.odtText.isValid(error)) { return false; }
    if (options.odtText.enabled && format != Format::Odt) {
        errorText(error, tr("Профиль шрифта обычных абзацев поддерживается только ODT."));
        return false;
    }
    if (!options.htmlText.isValid(error)) { return false; }
    if (options.htmlText.enabled && format != Format::Html) {
        errorText(error, tr("Профиль шрифта обычных абзацев HTML поддерживается только HTML."));
        return false;
    }
    if (options.paragraph.enabled && format != Format::Html && format != Format::Odt
        && format != Format::Epub && !latexParagraphs) {
        errorText(error, tr("Параметры абзаца поддерживаются для HTML, ODT, EPUB и PDF/XeLaTeX, но не этого движка/формата."));
        return false;
    }
    if ((format == Format::Pdf || format == Format::Odt || format == Format::Html)
        && !options.page.isValid(error)) {
        return false;
    }
    if (options.paragraph.enabled && (format == Format::Html || format == Format::Odt || latexParagraphs)
        && options.paragraph.firstLineMm >= options.page.contentSizeMm().width()) {
        errorText(error, tr("Отступ первой строки должен быть меньше ширины области текста."));
        return false;
    }
    if (format == Format::Pdf) {
        if (!options.page.isValid(error)) {
            return false;
        }
        if (QFileInfo(m_pdfEngine).baseName() == QStringLiteral("typst")
            && options.page != PageOptions{}) {
            errorText(error, tr("Пользовательская страница пока поддерживается только PDF/XeLaTeX. "
                               "Для Typst используйте стандартную A4 с полями 25 мм."));
            return false;
        }
        static const QRegularExpression fontName(QStringLiteral("\\A[\\p{L}\\p{N} ._+,\\-]{1,120}\\z"));
        if (!fontName.match(options.pdfFont).hasMatch()
            || !fontName.match(options.pdfMonoFont).hasMatch()) {
            errorText(error, tr("Укажите имена установленных PDF-шрифтов без управляющих символов "
                               "и фрагментов шаблонного кода (до 120 символов)."));
            return false;
        }
    }
    if ((options.diagrams.dpi != 150 && options.diagrams.dpi != 300)
        || !(options.diagrams.maximumWidthMm == 0
             || (options.diagrams.maximumWidthMm >= 10 && options.diagrams.maximumWidthMm <= 500))
        || !(options.diagrams.maximumHeightMm >= 0 && options.diagrams.maximumHeightMm <= 500)
        || (options.diagrams.overflow != DiagramOptions::OverflowPolicy::Automatic
            && options.diagrams.overflow != DiagramOptions::OverflowPolicy::Warn
            && options.diagrams.overflow != DiagramOptions::OverflowPolicy::Paginate)) {
        errorText(error, tr("Некорректное качество или ширина диаграмм."));
        return false;
    }
    const bool reflowable = format == Format::Epub || format == Format::Fb2;
    if (reflowable && (options.diagrams.maximumWidthMm != 0 || options.diagrams.maximumHeightMm != 0)) {
        errorText(error, tr("EPUB/FB2 используют экранный профиль, а не ограничения диаграмм в миллиметрах."));
        return false;
    }
    const bool paginationSupported = reflowable || format == Format::Odt || (format == Format::Pdf
        && QFileInfo(m_pdfEngine).baseName() != QStringLiteral("typst"));
    if (options.diagrams.overflow == DiagramOptions::OverflowPolicy::Paginate && !paginationSupported) {
        errorText(error, tr("Разбиение диаграмм поддерживается только PDF/XeLaTeX, ODT, EPUB и FB2."));
        return false;
    }
    if (!isAvailable(format)) {
        errorText(error, tr("Для экспорта нужен Pandoc; для PDF дополнительно требуется Typst или XeLaTeX."));
        return false;
    }
    const QString suffix = extension(format);
    if (suffix.isEmpty() || target.isEmpty()) {
        errorText(error, tr("Выберите поддерживаемый формат и целевой файл."));
        return false;
    }
    m_target = QFileInfo(target).absoluteFilePath();
    const QFileInfo targetInfo(m_target);
    const QFileInfo sourceInfo(sourcePath);
    if (!sourcePath.isEmpty()
        && (sourceInfo.absoluteFilePath() == m_target
            || (!sourceInfo.canonicalFilePath().isEmpty()
                && sourceInfo.canonicalFilePath() == targetInfo.canonicalFilePath()))) {
        errorText(error, tr("Нельзя заменять исходный Markdown-файл результатом экспорта."));
        return false;
    }
    m_targetExisted = targetInfo.exists();
    m_targetHash.clear();
    if (targetInfo.isSymLink() || targetInfo.isDir()
        || (m_targetExisted && (!options.overwrite || !fileHash(m_target, &m_targetHash)))) {
        errorText(error, tr("Целевой файл уже существует или недоступен для безопасной перезаписи."));
        return false;
    }
    m_temporary = std::make_unique<QTemporaryDir>(targetInfo.absolutePath()
                                                + QStringLiteral("/.mdgui-export-XXXXXX"));
    if (!m_temporary->isValid()) {
        errorText(error, tr("Не удалось создать временный каталог рядом с целевым файлом."));
        m_temporary.reset();
        return false;
    }
    m_output = m_temporary->filePath(QStringLiteral("document.") + suffix);
    QStringList arguments = {QStringLiteral("--from=gfm"), QStringLiteral("--standalone"),
                              QStringLiteral("--output=") + m_output};
    const bool typstPdf = format == Format::Pdf && QFileInfo(m_pdfEngine).baseName() == QStringLiteral("typst");
    auto environment = QProcessEnvironment::systemEnvironment();
    if (typstPdf) {
        // Pandoc 3.11 selects relative media paths only for the literal "typst",
        // not an absolute executable path. Keep the chosen executable first in
        // this process's PATH; do not change the application's environment.
        environment.insert("PATH", QFileInfo(m_pdfEngine).absolutePath() + QDir::listSeparator()
            + environment.value("PATH"));
    }
    m_process.setProcessEnvironment(environment);
    if (format != Format::Pdf) {
        arguments.append(QStringLiteral("--to=") + (format == Format::Epub ? QStringLiteral("epub3") : suffix));
    } else {
        arguments.append(QStringLiteral("--pdf-engine=") + (typstPdf ? QStringLiteral("typst") : m_pdfEngine));
        arguments.append(QStringLiteral("--variable=mainfont:") + options.pdfFont);
        if (options.pdfText.size != PdfTextOptions::Size::Default) {
            arguments.append(QStringLiteral("--variable=fontsize:%1pt")
                .arg(static_cast<int>(options.pdfText.size)));
        }
        // Pandoc's native templates use different names for the code font.
        const bool typst = QFileInfo(m_pdfEngine).baseName() == QStringLiteral("typst");
        arguments.append((typst ? QStringLiteral("--variable=codefont:")
                                : QStringLiteral("--variable=monofont:")) + options.pdfMonoFont);
        if (typst) {
            // The native template accepts a margin map, not a geometry string.
            const QJsonObject margins{{"left", "25mm"}, {"right", "25mm"},
                                      {"top", "25mm"}, {"bottom", "25mm"}};
            const QByteArray metadata = QJsonDocument(QJsonObject{{"papersize", "a4"},
                                                                 {"margin", margins}}).toJson();
            const QString path = m_temporary->filePath(QStringLiteral("page.json"));
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(metadata) != metadata.size()
                || !file.commit()) {
                errorText(error, tr("Не удалось записать настройки страницы."));
                m_temporary.reset();
                return false;
            }
            arguments.append(QStringLiteral("--metadata-file=") + path);
        } else {
            arguments.append(QStringLiteral("--pdf-engine-opt=-halt-on-error"));
            const auto& page = options.page;
            const QSizeF size = page.sizeMm();
            arguments.append(QStringLiteral("--variable=geometry:paperwidth=%1mm,paperheight=%2mm,"
                                            "left=%3mm,right=%4mm,top=%5mm,bottom=%6mm")
                .arg(size.width(), 0, 'f', 1).arg(size.height(), 0, 'f', 1)
                .arg(page.leftMm, 0, 'f', 1).arg(page.rightMm, 0, 'f', 1)
                .arg(page.topMm, 0, 'f', 1).arg(page.bottomMm, 0, 'f', 1));
        }
    }
    if (latexParagraphs) {
        const QString path = m_temporary->filePath(QStringLiteral("latex_code.lua"));
        QFile resource(QStringLiteral(":/export/latex_code.lua"));
        QSaveFile file(path);
        if (!resource.open(QIODevice::ReadOnly) || !file.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить перенос строк PDF-кода."));
            m_temporary.reset();
            return false;
        }
        const QByteArray script = resource.readAll();
        if (file.write(script) != script.size() || !file.commit()) {
            errorText(error, tr("Не удалось записать настройки переноса PDF-кода."));
            m_temporary.reset();
            return false;
        }
        arguments.append(QStringLiteral("--lua-filter=") + path);
    }
    if (latexParagraphs) {
        const QString path = m_temporary->filePath(QStringLiteral("latex_tables.lua"));
        QFile resource(QStringLiteral(":/export/latex_tables.lua"));
        QSaveFile file(path);
        if (!resource.open(QIODevice::ReadOnly) || !file.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить оформление PDF-таблиц."));
            m_temporary.reset();
            return false;
        }
        const QByteArray script = resource.readAll();
        if (file.write(script) != script.size() || !file.commit()) {
            errorText(error, tr("Не удалось записать оформление PDF-таблиц."));
            m_temporary.reset();
            return false;
        }
        arguments.append(QStringLiteral("--lua-filter=") + path);
    }
    if (latexParagraphs) {
        const QString settingsPath = m_temporary->filePath(QStringLiteral("paragraph-style.tsv"));
        const QString filterPath = m_temporary->filePath(QStringLiteral("latex_paragraphs.lua"));
        QFile resource(QStringLiteral(":/export/latex_paragraphs.lua"));
        QSaveFile settingsFile(settingsPath);
        QSaveFile filterFile(filterPath);
        if (!resource.open(QIODevice::ReadOnly) || !settingsFile.open(QIODevice::WriteOnly)
            || !filterFile.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить оформление PDF-абзацев."));
            m_temporary.reset();
            return false;
        }
        const QByteArray settings = options.paragraph.enabled
            ? LatexStyles::paragraphSettings(options.paragraph) : QByteArray("disabled\n");
        const QByteArray script = resource.readAll();
        if (settingsFile.write(settings) != settings.size() || !settingsFile.commit()
            || filterFile.write(script) != script.size() || !filterFile.commit()) {
            errorText(error, tr("Не удалось записать оформление PDF-абзацев."));
            m_temporary.reset();
            return false;
        }
        // Classify original paragraphs before diagram_figures inserts TeX blocks.
        arguments.append(QStringLiteral("--lua-filter=") + filterPath);
    }
    if (format == Format::Odt && options.odtText.enabled) {
        const QString path = m_temporary->filePath(QStringLiteral("odt_text.lua"));
        QFile resource(QStringLiteral(":/export/odt_text.lua"));
        QSaveFile file(path);
        if (!resource.open(QIODevice::ReadOnly) || !file.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить шрифт ODT."));
            m_temporary.reset();
            return false;
        }
        const QByteArray script = resource.readAll();
        if (file.write(script) != script.size() || !file.commit()) {
            errorText(error, tr("Не удалось записать фильтр шрифта ODT."));
            m_temporary.reset();
            return false;
        }
        arguments.append(QStringLiteral("--lua-filter=") + path);
    }
    if (format == Format::Odt && options.paragraph.enabled) {
        const QString filterPath = m_temporary->filePath(QStringLiteral("odt_paragraphs.lua"));
        QFile resource(QStringLiteral(":/export/odt_paragraphs.lua"));
        QSaveFile filterFile(filterPath);
        if (!resource.open(QIODevice::ReadOnly) || !filterFile.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить оформление ODT-абзацев."));
            m_temporary.reset();
            return false;
        }
        const QByteArray script = resource.readAll();
        if (filterFile.write(script) != script.size() || !filterFile.commit()) {
            errorText(error, tr("Не удалось записать оформление ODT-абзацев."));
            m_temporary.reset();
            return false;
        }
        arguments.append(QStringLiteral("--lua-filter=") + filterPath);
    }
    if (epubParagraphs || epubText) {
        const QString filterPath = m_temporary->filePath(QStringLiteral("epub_paragraphs.lua"));
        QFile resource(QStringLiteral(":/export/epub_paragraphs.lua"));
        QSaveFile filterFile(filterPath);
        if (!resource.open(QIODevice::ReadOnly) || !filterFile.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить оформление EPUB-абзацев."));
            m_temporary.reset();
            return false;
        }
        const QByteArray script = resource.readAll();
        if (filterFile.write(script) != script.size() || !filterFile.commit()) {
            errorText(error, tr("Не удалось записать оформление EPUB-абзацев."));
            m_temporary.reset();
            return false;
        }
        arguments.append(QStringLiteral("--lua-filter=") + filterPath);
    }
    if (paginationSupported) {
        const QString filterPath = m_temporary->filePath(QStringLiteral("diagram_figures.lua"));
        QFile resource(QStringLiteral(":/export/diagram_figures.lua"));
        QSaveFile filterFile(filterPath);
        if (!resource.open(QIODevice::ReadOnly) || !filterFile.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить оформление диаграмм."));
            m_temporary.reset();
            return false;
        }
        const QByteArray script = resource.readAll();
        if (filterFile.write(script) != script.size() || !filterFile.commit()) {
            errorText(error, tr("Не удалось записать оформление диаграмм."));
            m_temporary.reset();
            return false;
        }
        arguments.append(QStringLiteral("--lua-filter=") + filterPath);
    }
    if (format == Format::Epub) {
        const QString cssPath = m_temporary->filePath(QStringLiteral("diagram_ebook.html"));
        QFile resource(QStringLiteral(":/export/diagram_ebook.css"));
        QSaveFile cssFile(cssPath);
        if (!resource.open(QIODevice::ReadOnly) || !cssFile.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить оформление EPUB-диаграмм."));
            m_temporary.reset();
            return false;
        }
        // A second --css file replaces Pandoc's default ebook stylesheet.
        // Header CSS augments it without changing ordinary text/code/table styles.
        const QByteArray css = QByteArrayLiteral("<style type=\"text/css\">\n")
            + resource.readAll() + QByteArrayLiteral("\n</style>\n")
            + HtmlStyles::epubParagraphHeader(options.paragraph)
            + HtmlStyles::epubTextHeader(options.epubText);
        if (cssFile.write(css) != css.size() || !cssFile.commit()) {
            errorText(error, tr("Не удалось записать оформление EPUB-диаграмм."));
            m_temporary.reset();
            return false;
        }
        arguments.append(QStringLiteral("--include-in-header=") + cssPath);
    }
    if (!options.title.isEmpty()) {
        arguments.append(QStringLiteral("--metadata=title:") + options.title);
    }
    if (!options.author.isEmpty()) {
        arguments.append(QStringLiteral("--metadata=author:") + options.author);
    }
    const QString resourceDirectory = sourcePath.isEmpty() ? QDir::currentPath()
                                                : QFileInfo(sourcePath).absolutePath();
    if (!QFileInfo(resourceDirectory).isDir()) {
        errorText(error, tr("Каталог исходного документа недоступен для загрузки изображений."));
        m_temporary.reset();
        return false;
    }
    arguments.append(QStringLiteral("--resource-path=") + resourceDirectory);
    if (format == Format::Html) {
        const QString headerPath = m_temporary->filePath(QStringLiteral("print-page.html"));
        const QByteArray header = HtmlStyles::printHeader(options.page)
            + HtmlStyles::paragraphHeader(options.paragraph) + HtmlStyles::textHeader(options.htmlText);
        QSaveFile headerFile(headerPath);
        if (!headerFile.open(QIODevice::WriteOnly) || headerFile.write(header) != header.size()
            || !headerFile.commit()) {
            errorText(error, tr("Не удалось записать печатный профиль HTML."));
            m_temporary.reset();
            return false;
        }
        arguments.append(QStringLiteral("--include-in-header=") + headerPath);
        if (options.paragraph.enabled || options.htmlText.enabled) {
            const QString filterPath = m_temporary->filePath(QStringLiteral("html_paragraphs.lua"));
            QFile resource(QStringLiteral(":/export/html_paragraphs.lua"));
            QSaveFile filterFile(filterPath);
            if (!resource.open(QIODevice::ReadOnly) || !filterFile.open(QIODevice::WriteOnly)) {
                errorText(error, tr("Не удалось подготовить оформление HTML-абзацев."));
                m_temporary.reset();
                return false;
            }
            const QByteArray script = resource.readAll();
            if (filterFile.write(script) != script.size() || !filterFile.commit()) {
                errorText(error, tr("Не удалось записать оформление HTML-абзацев."));
                m_temporary.reset();
                return false;
            }
            arguments.append(QStringLiteral("--lua-filter=") + filterPath);
        }
        arguments.append(QStringLiteral("--embed-resources"));
    }
    // Typst and Pandoc's media files stay under the private export root. Source
    // images are still read through --resource-path, including read-only projects.
    m_process.setWorkingDirectory(typstPdf ? m_temporary->path() : resourceDirectory);
    if (source.contains(QLatin1Char('$'))) {
        const QString filterPath = m_temporary->filePath(QStringLiteral("math_images.lua"));
        QFile resource(QStringLiteral(":/export/math_images.lua"));
        QSaveFile file(filterPath);
        if (!resource.open(QIODevice::ReadOnly) || !file.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить оформление формул."));
            m_temporary.reset();
            return false;
        }
        const auto script = resource.readAll();
        if (file.write(script) != script.size() || !file.commit()) {
            errorText(error, tr("Не удалось записать оформление формул."));
            m_temporary.reset();
            return false;
        }
        arguments.append(QStringLiteral("--lua-filter=") + filterPath);
    }
    m_arguments = arguments;
    if (format == Format::Odt && options.odtEditableMath && source.contains(QLatin1Char('$'))) {
        const auto filterPath = m_temporary->filePath(QStringLiteral("odt_math.lua"));
        QFile resource(QStringLiteral(":/export/odt_math.lua"));
        QSaveFile file(filterPath);
        if (!resource.open(QIODevice::ReadOnly) || !file.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить редактируемые формулы ODT."));
            m_temporary.reset(); return false;
        }
        const auto script = resource.readAll();
        if (file.write(script) != script.size() || !file.commit()) {
            errorText(error, tr("Не удалось записать оформление формул ODT."));
            m_temporary.reset(); return false;
        }
        m_arguments.append(QStringLiteral("--lua-filter=") + filterPath);
    }
    const bool mathml = options.htmlEpubMathml && (format == Format::Html || format == Format::Epub);
    if (format == Format::Epub && !mathml && source.contains(QLatin1Char('$'))) {
        const auto filterPath = m_temporary->filePath(QStringLiteral("epub_png_math.lua"));
        QFile resource(QStringLiteral(":/export/epub_png_math.lua"));
        QSaveFile file(filterPath);
        if (!resource.open(QIODevice::ReadOnly) || !file.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить оформление PNG-формул EPUB."));
            m_temporary.reset();
            return false;
        }
        const auto script = resource.readAll();
        if (file.write(script) != script.size() || !file.commit()) {
            errorText(error, tr("Не удалось записать оформление PNG-формул EPUB."));
            m_temporary.reset();
            return false;
        }
        m_arguments.append(QStringLiteral("--lua-filter=") + filterPath);
    }
    if (mathml && source.contains(QLatin1Char('$'))) {
        const auto filterPath = m_temporary->filePath(QStringLiteral("mathml.lua"));
        QFile resource(QStringLiteral(":/export/mathml.lua"));
        QSaveFile file(filterPath);
        if (!resource.open(QIODevice::ReadOnly) || !file.open(QIODevice::WriteOnly)) {
            errorText(error, tr("Не удалось подготовить MathML."));
            m_temporary.reset(); return false;
        }
        const auto script = resource.readAll();
        if (file.write(script) != script.size() || !file.commit()) {
            errorText(error, tr("Не удалось записать фильтр MathML."));
            m_temporary.reset(); return false;
        }
        m_arguments.append(QStringLiteral("--lua-filter=") + filterPath);
    }
    m_mathml.clear();
    m_isMathmlEpub = format == Format::Epub;
    m_odtMath.clear();
    m_mathSourceSha256 = format == Format::Odt && options.odtEditableMath
        ? QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256).toHex() : QByteArray();
    m_warnings.clear();
    m_log.clear();
    m_processGroup = 0;
    m_cancelled = false;
    m_busy = true;
    DiagramOptions diagrams = options.diagrams;
    if (diagrams.overflow == DiagramOptions::OverflowPolicy::Automatic) {
        diagrams.overflow = paginationSupported ? DiagramOptions::OverflowPolicy::Paginate
                                                : DiagramOptions::OverflowPolicy::Warn;
    }
    m_isOdt = format == Format::Odt;
    m_page = options.page;
    m_paragraph = options.paragraph;
    m_odtText = options.odtText;
    m_figures = 0;
    if (format == Format::Pdf || format == Format::Odt) {
        const QSizeF area = options.page.contentSizeMm();
        // Pandoc's default ODT footer consumes 0.4in + 0.2in (15.24mm)
        // inside the page area. Reserve 16mm for it in addition to the caption.
        // The crop planner retains readable detail fragments when needed.
        const double reserve = format == Format::Odt ? 36.0 : 20.0;
        diagrams.maximumWidthMm = diagrams.maximumWidthMm == 0 ? area.width()
            : qMin(diagrams.maximumWidthMm, area.width());
        diagrams.maximumHeightMm = diagrams.maximumHeightMm == 0 ? area.height() - reserve
            : qMin(diagrams.maximumHeightMm, area.height() - reserve);
    }
    m_preparation = std::make_unique<ExportPreparation>(source, m_temporary->path(),
        format == Format::Html, m_mermaidProgram.isEmpty() ? MermaidRenderer::findProgram() : m_mermaidProgram, diagrams, reflowable,
        format == Format::Odt && options.odtEditableMath ? ExportPreparation::MathMode::EditableOdt
            : mathml ? ExportPreparation::MathMode::Mathml
            : options.pdfVectorMath && latexParagraphs ? ExportPreparation::MathMode::VectorPdf
                                                     : ExportPreparation::MathMode::Png);
    // HTML paragraph and font styling need exact image/caption pairs, even though
    // HTML never splits diagrams into physical-page fragments.
    const bool writeFigureManifest = paginationSupported
        || (format == Format::Html && (options.paragraph.enabled || options.htmlText.enabled));
    connect(m_preparation.get(), &QThread::finished, this, [this, writeFigureManifest,
        epubParagraphs, epubText, mathFallback = options.pdfVectorMath && format == Format::Pdf && !latexParagraphs] {
        const auto prepared = m_preparation->result;
        if (m_cancelled || !prepared.error.isEmpty()) {
            complete(false, m_cancelled ? tr("Экспорт отменён.") : prepared.error);
            return;
        }
        m_odtMath = prepared.odtMath;
        m_mathml = prepared.mathml;
        if (QFileInfo::exists(m_temporary->filePath(QStringLiteral("mathml.lua")))) {
            QSaveFile manifest(m_temporary->filePath(QStringLiteral("mathml-math.tsv")));
            if (!manifest.open(QIODevice::WriteOnly)
                || manifest.write(prepared.mathmlManifest) != prepared.mathmlManifest.size()
                || !manifest.commit()) {
                complete(false, tr("Не удалось записать данные MathML.")); return;
            }
        }
        if (!m_mathml.isEmpty()) {
            m_arguments.append(QStringLiteral("--mathml"));
            if (m_isMathmlEpub) {
                m_arguments.append(QStringLiteral("--epub-subdirectory=EPUB"));
            } else {
                const auto path = m_temporary->filePath(QStringLiteral("mathml-font.html"));
                const auto header = QByteArray("<style id=\"mdgui-math-style\">\n")
                    + MathmlExport::css(false) + "</style>\n";
                QSaveFile file(path);
                if (!file.open(QIODevice::WriteOnly) || file.write(header) != header.size() || !file.commit()) {
                    complete(false, tr("Не удалось встроить математический шрифт.")); return;
                }
                m_arguments.append(QStringLiteral("--include-in-header=") + path);
            }
        }
        if (QFileInfo::exists(m_temporary->filePath(QStringLiteral("odt_math.lua")))) {
            QSaveFile manifest(m_temporary->filePath(QStringLiteral("odt-math.tsv")));
            if (!manifest.open(QIODevice::WriteOnly)
                || manifest.write(prepared.odtMathManifest) != prepared.odtMathManifest.size()
                || !manifest.commit()) {
                complete(false, tr("Не удалось записать данные формул ODT.")); return;
            }
        }
        if (QFileInfo::exists(m_temporary->filePath(QStringLiteral("math_images.lua")))) {
            QSaveFile manifest(m_temporary->filePath(QStringLiteral("math-images.tsv")));
            if (!manifest.open(QIODevice::WriteOnly)
                || manifest.write(prepared.mathManifest) != prepared.mathManifest.size()
                || !manifest.commit()) {
                complete(false, tr("Не удалось записать размеры формул."));
                return;
            }
        }
        m_figures = static_cast<int>(prepared.figureManifest.count('\n'));
        if (writeFigureManifest) {
            QSaveFile manifest(m_temporary->filePath(QStringLiteral("diagram-figures.tsv")));
            if (!manifest.open(QIODevice::WriteOnly)
                || manifest.write(prepared.figureManifest) != prepared.figureManifest.size()
                || !manifest.commit()) {
                complete(false, tr("Не удалось записать список диаграмм."));
                return;
            }
        }
        m_warnings = prepared.warnings;
        if (mathFallback && !prepared.mathManifest.isEmpty()) {
            m_warnings.append(tr("Векторные формулы поддерживаются для XeLaTeX; "
                                 "для выбранного движка использованы PNG."));
        }
        if (epubParagraphs) {
            m_warnings.append(tr("EPUB: настройки абзацев рекомендательны; читалка может переопределять "
                                 "выравнивание, отступы и интервалы. Формат бумаги не применяется."));
        }
        if (epubText) {
            m_warnings.append(tr("EPUB: шрифт и кегль обычных абзацев рекомендательны; читалка может "
                "заменять семейство и размер. Шрифт не встраивается; бумага не применяется."));
        }
        m_source = prepared.markdown.toUtf8();
        emit progress(tr("Конвертация документа…"));
        m_process.start(m_pandoc, m_arguments);
    });
    emit started();
    emit progress(tr("Подготовка формул и диаграмм…"));
    m_preparation->start();
    if (m_cancelled) {
        m_preparation->requestInterruption();
    }
    return true;
}

void ExportService::killProcessGroup(int signal)
{
#ifdef Q_OS_WIN
    if (signal == forceStopSignal && m_windowsJob) {
        m_windowsJob->kill();
    }
#else
    if (m_processGroup > 0) {
        ::kill(-static_cast<pid_t>(m_processGroup), signal);
    }
#endif
}

void ExportService::cancel()
{
    if (!m_busy) {
        return;
    }
    m_cancelled = true;
    if (m_preparation) {
        m_preparation->requestInterruption();
    }
    if (m_odtStyles) {
        m_odtStyles->requestInterruption();
    }
    if (m_mathmlWorker) { m_mathmlWorker->requestInterruption(); }
    // Do not signal a forked child before exec: it may still inherit the parent's
    // handlers. The started callback retries cancellation after startup completes.
    if (m_process.state() != QProcess::Running) {
        return;
    }
    killProcessGroup(gracefulStopSignal);
    m_process.terminate();
    m_killTimer.start();
}

bool ExportService::publish(QString* error)
{
    QByteArray currentHash;
    const QFileInfo targetInfo(m_target);
    const bool exists = targetInfo.exists();
    if (targetInfo.isSymLink() || targetInfo.isDir() || exists != m_targetExisted
        || (exists && (!fileHash(m_target, &currentHash) || currentHash != m_targetHash))) {
        errorText(error, tr("Целевой файл изменился во время экспорта. Внешние изменения сохранены."));
        return false;
    }
    QFile source(m_output);
    if (!source.open(QIODevice::ReadOnly) || source.size() == 0) {
        errorText(error, tr("Конвертер не создал непустой результат."));
        return false;
    }
    QSaveFile target(m_target);
    if (!target.open(QIODevice::WriteOnly)) {
        errorText(error, tr("Не удалось открыть результат для записи: %1").arg(target.errorString()));
        return false;
    }
    while (!source.atEnd()) {
        const QByteArray bytes = source.read(64 * 1024);
        if (source.error() != QFileDevice::NoError || target.write(bytes) != bytes.size()) {
            errorText(error, tr("Ошибка записи результата экспорта."));
            return false;
        }
    }
    if (!target.commit()) {
        errorText(error, tr("Не удалось завершить запись: %1").arg(target.errorString()));
        return false;
    }
    return true;
}

void ExportService::processFinished(int exitCode, QProcess::ExitStatus status)
{
    if (!m_busy) {
        return;
    }
    m_log.append(m_process.readAll().left(4096));
    if (m_cancelled) {
        killProcessGroup(forceStopSignal);
        complete(false, tr("Экспорт отменён."));
    } else if (status != QProcess::NormalExit || exitCode != 0) {
        QString message = tr("Ошибка конвертера (%1):\n%2")
            .arg(exitCode).arg(QString::fromUtf8(m_log));
        if (m_log.contains("! Package mdgui Error: MDGUI code line exceeds page height.")) {
            message = tr("PDF: одна строка кода после переноса превышает высоту области печати. "
                         "Разбейте эту строку вручную или увеличьте область печати. "
                         "Шрифт не уменьшен; прежний результат не заменён.\n\n%1").arg(message);
        } else if (m_log.contains("! Package mdgui Error: MDGUI math area too narrow.")) {
            message = tr("PDF: готовую формулу пришлось бы уменьшить более чем вдвое, чтобы она поместилась "
                         "в ячейке или текущей области текста. Увеличьте ширину столбца, выберите альбомную "
                         "страницу или вынесите формулу из таблицы. Прежний результат не заменён.\n\n%1").arg(message);
        } else if (m_log.contains("! Package mdgui Error: MDGUI code area too narrow.")) {
            message = tr("PDF: область кода слишком узкая для отступа продолжения и одного символа. "
                         "Увеличьте область печати или уменьшите вложенность списка/цитаты. "
                         "Шрифт не уменьшен; прежний результат не заменён.\n\n%1").arg(message);
        } else if (m_log.contains("! Package mdgui Error: MDGUI code cluster exceeds line width.")) {
            message = tr("PDF: неразрывный кластер кода шире строки в выбранном шрифте. "
                         "Увеличьте область печати или уменьшите вложенность списка/цитаты. "
                         "Шрифт не уменьшен; прежний результат не заменён.\n\n%1").arg(message);
        } else if (m_log.contains("MDGUI code text mapper unavailable")
                   || m_log.contains("MDGUI code break scanner unavailable")) {
            message = tr("PDF: недоступен механизм безопасного переноса Unicode в коде. "
                         "Нужны актуальные LaTeX3 и fvextra. "
                         "Исходник не изменён; прежний результат не заменён.\n\n%1").arg(message);
        } else if (m_log.contains("! Missing character:")) {
            message = tr("PDF: выбранный шрифт не содержит один из символов кода. "
                         "Выберите моноширинный шрифт с нужными символами. "
                         "Исходник не изменён; прежний результат не заменён.\n\n%1").arg(message);
        }
        complete(false, message);
    } else if (m_isOdt) {
        int spans = -1;
        if (m_odtText.enabled) {
            QFile count(m_temporary->filePath(QStringLiteral("odt-text-count.txt")));
            const QByteArray bytes = count.open(QIODevice::ReadOnly) ? count.read(32) : QByteArray();
            static const QRegularExpression integer(QStringLiteral("\\A(?:0|[1-9][0-9]{0,5})\\z"));
            if (!integer.match(QString::fromLatin1(bytes)).hasMatch()
                || bytes.toInt() > 100000 || !count.atEnd()) {
                complete(false, tr("ODT: конвертер не подтвердил применение шрифтового профиля."));
                return;
            }
            spans = bytes.toInt();
        }
        m_odtStyles = std::make_unique<OdtStyleWorker>(m_output, m_page, m_figures, m_paragraph,
                                                     m_odtText, spans, m_odtMath, m_mathSourceSha256);
        connect(m_odtStyles.get(), &QThread::finished, this, [this] {
            if (m_cancelled || !m_odtStyles->error.isEmpty()) {
                complete(false, m_cancelled ? tr("Экспорт отменён.") : m_odtStyles->error);
            } else {
                m_warnings.append(m_odtStyles->warnings);
                publishResult();
            }
        });
        emit progress(m_odtMath.isEmpty() ? tr("Оформление ODT…")
                                        : tr("Проверка формул и оформление ODT…"));
        m_odtStyles->start();
        if (m_cancelled) {
            m_odtStyles->requestInterruption();
        }
    } else if (!m_mathml.isEmpty()) {
        m_mathmlWorker = std::make_unique<MathmlWorker>(m_output, m_isMathmlEpub, m_mathml);
        connect(m_mathmlWorker.get(), &QThread::finished, this, [this] {
            if (m_cancelled || !m_mathmlWorker->error.isEmpty()) {
                complete(false, m_cancelled ? tr("Экспорт отменён.") : m_mathmlWorker->error);
            } else {
                m_warnings.append(m_mathmlWorker->warnings);
                publishResult();
            }
        });
        emit progress(tr("Проверка MathML и встраивание шрифта…"));
        m_mathmlWorker->start();
        if (m_cancelled) { m_mathmlWorker->requestInterruption(); }
    } else {
        publishResult();
    }
}

void ExportService::publishResult()
{
    emit progress(tr("Запись результата…"));
    QString error;
    const bool success = !m_cancelled && publish(&error);
    QString message = m_cancelled ? tr("Экспорт отменён.")
        : success ? tr("Экспорт завершён: %1").arg(m_target) : error;
    if (success && !m_warnings.isEmpty()) {
        message += tr("\nПредупреждения:\n") + m_warnings.join(QLatin1Char('\n'));
    }
    complete(success, message);
}

void ExportService::complete(bool success, const QString& message)
{
    m_killTimer.stop();
    m_busy = false;
    m_processGroup = 0;
    m_source.clear();
    if (m_mathmlWorker) { m_mathmlWorker->wait(); m_mathmlWorker.reset(); }
    m_mathml.clear();
    if (m_odtStyles) {
        m_odtStyles->wait();
        m_odtStyles.reset();
    }
    if (m_preparation) {
        m_preparation->wait();
        m_preparation.reset();
    }
    m_odtMath.clear();
    m_mathSourceSha256.clear();
    m_temporary.reset();
    emit finished(success, message);
}
