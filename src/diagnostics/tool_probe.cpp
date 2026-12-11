#include "tool_probe.h"
#include "mermaid_checks.h"
#include "pdf_checks.h"
#include "export/export_service.h"
#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <utility>

ToolProbe::ToolProbe(QList<ToolSpec> tools, QObject* parent, int timeoutMs)
    : QObject(parent), m_tools(std::move(tools)), m_timeoutMs(timeoutMs)
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(timeoutMs);
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        m_stopReason = tr("Превышено время ожидания");
        if (m_export) { m_export->cancel(); } else { m_process.kill(); }
    });
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &ToolProbe::collectOutput);
    connect(&m_process, &QProcess::readyReadStandardError, this, &ToolProbe::collectOutput);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) { finish(false, tr("Не удалось запустить: %1").arg(m_process.errorString())); }
    });
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exit) {
        if (!m_active) { return; }
        collectOutput();
        const bool normal = exit == QProcess::NormalExit && code == 0;
        if (m_tools.at(m_results.size()).check == ToolCheck::Pdf) {
            if (!m_stopReason.isEmpty() || !normal) {
                finish(false, m_stopReason.isEmpty() ? tr("Ошибка компиляции PDF (код %1)").arg(code) : m_stopReason);
                return;
            }
            const auto error = PdfChecks::readArtifact(m_pdfDirectory->path(), &m_artifact);
            finish(error.isEmpty(), error.isEmpty() ? tr("Создан PDF встроенного образца") : error);
            return;
        }
        const auto answer = m_tools.at(m_results.size()).check == ToolCheck::Version ? m_output + m_error : m_output;
        const bool empty = QString::fromUtf8(answer).trimmed().isEmpty();
        const bool ok = m_stopReason.isEmpty() && normal && !empty;
        if (ok && m_tools.at(m_results.size()).check == ToolCheck::Mermaid) {
            const auto error = MermaidChecks::svgError(m_output);
            if (!error.isEmpty()) { finish(false, error); return; }
        }
        finish(ok, !m_stopReason.isEmpty() ? m_stopReason : ok ? tr("Ответ получен")
            : normal && empty ? tr("Пустой ответ на запрос")
            : tr("Ошибка запроса (код %1)").arg(code));
    });
}
void ToolProbe::collectOutput()
{
    if (!m_active || !m_stopReason.isEmpty()) { return; }
    const auto limit = qBound(qsizetype(1024), m_tools.at(m_results.size()).outputLimit, qsizetype(128 * 1024));
    m_process.setReadChannel(QProcess::StandardOutput);
    m_output += m_process.read(limit + 1 - m_output.size() - m_error.size());
    m_process.setReadChannel(QProcess::StandardError);
    m_error += m_process.read(limit + 1 - m_output.size() - m_error.size());
    m_process.setReadChannel(QProcess::StandardOutput);
    if (m_output.size() + m_error.size() > limit) {
        m_output.truncate(limit);
        if (m_error.size() > limit - m_output.size()) { m_error.truncate(limit - m_output.size()); }
        m_stopReason = tr("Ответ превысил %1 КиБ").arg(limit / 1024);
        m_process.kill();
    }
}
ToolProbe::~ToolProbe()
{
    if (m_export) { m_export->disconnect(this); m_export.reset(); }
    disconnect(&m_process, nullptr, this, nullptr);
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(1000);
    }
}
const QList<ToolResult>& ToolProbe::results() const { return m_results; }
void ToolProbe::start()
{
    if (m_started) { return; }
    m_started = true;
    QTimer::singleShot(0, this, &ToolProbe::next);
}
void ToolProbe::next()
{
    m_export.reset();
    m_pdfDirectory.reset();
    if (m_results.size() == m_tools.size()) { emit completed(); return; }
    const auto tool = m_tools.at(m_results.size());
    m_output.clear(); m_error.clear(); m_artifact.clear(); m_stopReason.clear(); m_active = true;
    if (tool.program.isEmpty()) { finish(false, tr("Не найден")); return; }
    const QFileInfo file(tool.program);
    if (!file.isFile() || !file.isExecutable()) { finish(false, tr("Файл отсутствует или не исполняемый")); return; }
    if (tool.check == ToolCheck::PandocPdf) {
        const QFileInfo engine(tool.pdfEngine);
        if (tool.pdfEngine.isEmpty() || !engine.isFile() || !engine.isExecutable()) {
            finish(false, tr("Выбранный PDF-движок не найден или не исполняемый")); return;
        }
        auto name = engine.fileName().toLower();
        if (name.endsWith(".exe")) { name.chop(4); }
        if (name != "xelatex" && name != "typst") {
            finish(false, tr("Проба PDF поддерживает только XeLaTeX и Typst.")); return;
        }
        m_pdfDirectory = std::make_unique<QTemporaryDir>();
        if (!m_pdfDirectory->isValid()) { finish(false, tr("Не удалось создать временный каталог проверки")); return; }
        const auto error = PdfChecks::preparePipeline(m_pdfDirectory->path());
        if (!error.isEmpty()) { finish(false, error); return; }
        m_export = std::make_unique<ExportService>(nullptr, tool.program, tool.pdfEngine);
        connect(m_export.get(), &ExportService::finished, this, [this](bool success, const QString& message) {
            const auto limit = qBound(qsizetype(1024), m_tools.at(m_results.size()).outputLimit, qsizetype(128 * 1024));
            const auto bytes = message.toUtf8();
            m_output = bytes.left(limit);
            if (bytes.size() > limit) { m_error = tr("Журнал в отчёте усечён до %1 КиБ.").arg(limit / 1024).toUtf8(); }
            if (!m_stopReason.isEmpty() || !success) {
                finish(false, m_stopReason.isEmpty() ? tr("Штатный PDF-экспорт образца завершился ошибкой") : m_stopReason);
                return;
            }
            const auto error = PdfChecks::readArtifact(m_pdfDirectory->path(), &m_artifact);
            finish(error.isEmpty(), error.isEmpty() ? tr("Штатный PDF-экспорт образца выполнен") : error);
        });
        const auto directory = QDir(m_pdfDirectory->path());
        QString startError;
        m_timer.start(tool.timeoutMs > 0 ? tool.timeoutMs : m_timeoutMs);
        if (!m_export->start(PdfChecks::pipelineSource(), directory.filePath("sample.md"),
                directory.filePath("sample.pdf"), ExportService::Format::Pdf, {}, &startError)) {
            m_output = startError.toUtf8(); finish(false, tr("Не удалось начать штатный PDF-экспорт образца"));
        }
        return;
    }
    const bool sample = tool.check == ToolCheck::Latex || tool.check == ToolCheck::Mermaid;
    if (sample && !m_directory.isValid()) {
        finish(false, tr("Не удалось создать временный каталог проверки")); return;
    }
    m_process.setWorkingDirectory(sample ? m_directory.path() : QString());
    if (tool.check == ToolCheck::Pdf) {
        m_pdfDirectory = std::make_unique<QTemporaryDir>();
        if (!m_pdfDirectory->isValid()) { finish(false, tr("Не удалось создать временный каталог проверки")); return; }
        const auto error = PdfChecks::prepare(tool.program, m_pdfDirectory->path());
        if (!error.isEmpty()) { finish(false, error); return; }
        m_process.setWorkingDirectory(m_pdfDirectory->path());
    }
    auto environment = QProcessEnvironment::systemEnvironment();
    if (tool.check == ToolCheck::Mermaid) {
        environment.insert("XDG_CACHE_HOME", m_directory.path());
        environment.insert("RAYON_NUM_THREADS", "1");
    }
    m_process.setProcessEnvironment(environment);
    m_process.start(tool.program, tool.arguments);
    if (m_active && m_process.state() != QProcess::NotRunning) {
        if (tool.check != ToolCheck::Pdf && !tool.input.isEmpty()) { m_process.write(tool.input); }
        m_process.closeWriteChannel();
        m_timer.start(tool.timeoutMs > 0 ? tool.timeoutMs : m_timeoutMs);
    }
}
void ToolProbe::finish(bool success, const QString& status)
{
    if (!m_active) { return; }
    m_active = false; m_timer.stop();
    const auto tool = m_tools.at(m_results.size());
    const bool version = tool.check == ToolCheck::Version;
    const auto output = QString::fromUtf8(m_output + (version ? QByteArray("\n") + m_error : QByteArray())).trimmed();
    m_results.append({tool, status, output, success, version ? QString() : QString::fromUtf8(m_error).trimmed(), m_artifact});
    emit updated();
    QTimer::singleShot(0, this, &ToolProbe::next);
}
