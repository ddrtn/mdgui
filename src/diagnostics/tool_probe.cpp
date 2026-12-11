#include "tool_probe.h"
#include <QFileInfo>
#include <utility>

ToolProbe::ToolProbe(QList<ToolSpec> tools, QObject* parent, int timeoutMs)
    : QObject(parent), m_tools(std::move(tools))
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(timeoutMs);
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        m_stopReason = tr("Превышено время ожидания");
        m_process.kill();
    });
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &ToolProbe::collectOutput);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) { finish(false, tr("Не удалось запустить: %1").arg(m_process.errorString())); }
    });
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exit) {
        if (!m_active) { return; }
        collectOutput();
        const bool normal = exit == QProcess::NormalExit && code == 0;
        const bool empty = QString::fromUtf8(m_output).trimmed().isEmpty();
        const bool ok = m_stopReason.isEmpty() && normal && !empty;
        finish(ok, !m_stopReason.isEmpty() ? m_stopReason : ok ? tr("Версия получена")
            : normal && empty ? tr("Пустой ответ на запрос версии")
            : tr("Ошибка запроса версии (код %1)").arg(code));
    });
}
void ToolProbe::collectOutput()
{
    if (!m_active || !m_stopReason.isEmpty()) { return; }
    constexpr qsizetype limit = 16 * 1024;
    m_output += m_process.read(limit + 1 - m_output.size());
    if (m_output.size() > limit) {
        m_output.truncate(limit);
        m_stopReason = tr("Ответ превысил 16 КиБ");
        m_process.kill();
    }
}
ToolProbe::~ToolProbe()
{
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
    if (m_results.size() == m_tools.size()) { emit completed(); return; }
    const auto tool = m_tools.at(m_results.size());
    m_output.clear(); m_stopReason.clear(); m_active = true;
    if (tool.program.isEmpty()) { finish(false, tr("Не найден")); return; }
    const QFileInfo file(tool.program);
    if (!file.isFile() || !file.isExecutable()) { finish(false, tr("Файл отсутствует или не исполняемый")); return; }
    m_process.start(tool.program, tool.arguments);
    if (m_active) { m_timer.start(); }
}
void ToolProbe::finish(bool success, const QString& status)
{
    if (!m_active) { return; }
    m_active = false; m_timer.stop();
    m_results.append({m_tools.at(m_results.size()), status, QString::fromUtf8(m_output).trimmed(), success});
    emit updated();
    QTimer::singleShot(0, this, &ToolProbe::next);
}
