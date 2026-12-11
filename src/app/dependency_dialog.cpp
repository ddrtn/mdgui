#include "dependency_dialog.h"
#include "diagnostics/pandoc_checks.h"
#include "diagnostics/mermaid_checks.h"
#include "diagnostics/pdf_checks.h"
#include "mdgui_build_id.h"
#include "mdgui_version.h"
#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>
#include <utility>

DependencyDialog::DependencyDialog(QList<ToolSpec> tools, const QString& availability, QWidget* parent)
    : QDialog(parent), m_probe(nullptr),
      m_report(new QPlainTextEdit(this)), m_availability(availability)
{
    setObjectName("dependencyDialog"); setWindowTitle(tr("Диагностика зависимостей"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(this);
    auto* note = new QLabel(tr("Проверяются версии, форматы/опции, подготовка LaTeX, встроенная Mermaid-диаграмма "
        "и PDF: отдельно движок и штатный экспорт через Pandoc (по 15 с на пробу плюс остановка). Образцы создаются во временном каталоге; "
        "это не заменяет экспорт вашего документа."), this);
    note->setWordWrap(true); layout->addWidget(note);
    m_report->setObjectName("dependencyReport"); m_report->setReadOnly(true); layout->addWidget(m_report);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* copy = buttons->addButton(tr("Копировать отчёт"), QDialogButtonBox::ActionRole);
    auto* paths = buttons->addButton(tr("Выбрать программы…"), QDialogButtonBox::ActionRole);
    paths->setObjectName("chooseToolPaths");
    connect(paths, &QPushButton::clicked, this, &DependencyDialog::pathsRequested);
    copy->setObjectName("copyDependencyReport");
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(m_report->toPlainText()); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject); layout->addWidget(buttons);
    auto size = QSize(650, 450);
    if (auto* current = screen()) { size = size.boundedTo(current->availableGeometry().size() - QSize(40, 40)); }
    resize(size); restart(std::move(tools), availability);
}
void DependencyDialog::restart(QList<ToolSpec> tools, const QString& availability)
{
    delete m_probe;
    m_probe = new ToolProbe(std::move(tools), this);
    m_availability = availability; m_complete = false;
    connect(m_probe, &ToolProbe::updated, this, &DependencyDialog::refresh);
    connect(m_probe, &ToolProbe::completed, this, [this] { m_complete = true; refresh(); });
    refresh(); m_probe->start();
}
void DependencyDialog::refresh()
{
    QString report = tr("MDGUI %1\nСборка: %2\nQt: %3\n\n%4\n\nXDG_DATA_HOME: %5\n")
        .arg(QStringLiteral(MDGUI_VERSION), QStringLiteral(MDGUI_BUILD_ID), QString::fromLatin1(qVersion()),
             m_availability, qEnvironmentVariable("XDG_DATA_HOME", tr("не задан")));
    report += m_complete ? tr("\nПроверка завершена.\n") : tr("\nПроверка выполняется…\n");
    report += PandocChecks::summary(m_probe->results());
    report += MermaidChecks::summary(m_probe->results());
    report += PdfChecks::summary(m_probe->results());
    report += PdfChecks::pipelineSummary(m_probe->results());
    for (const auto& result : m_probe->results()) {
        report += QString("\n%1\n%2\n%3\n%4\n").arg(result.tool.name,
            result.tool.program.isEmpty() ? tr("Путь не найден") : result.tool.program,
            result.status, result.tool.check == ToolCheck::Mermaid ? tr("SVG образца использован для проверки, полный текст в отчёт не включён.") + "\n" + result.diagnostics
                : result.tool.check == ToolCheck::Latex
                ? tr("Подготовленный LaTeX используется для проверки; полный текст шаблона в отчёт не включён.")
                + "\n" + result.diagnostics : result.output + "\n" + result.diagnostics);
    }
    m_report->setPlainText(report);
}
