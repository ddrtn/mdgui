#include "print_dialog.h"
#include "diagnostics/tool_paths.h"
#include "action_icons.h"
#include "export_page_widget.h"
#include "export_paragraph_widget.h"
#include "export_diagram_widget.h"
#include "font_family_picker.h"
#include "printing/print_document.h"

#include <QApplication>
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFileInfo>
#include <QFormLayout>
#include <QMessageBox>
#include <QPageSetupDialog>
#include <QPrintDialog>
#include <QPrinter>
#include <QPrintPreviewWidget>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QToolBar>
#include <QVBoxLayout>

namespace {
void errorMessage(QWidget* parent, const QString& text)
{
    QMessageBox box(QMessageBox::Warning, QObject::tr("Печать документа"), text, QMessageBox::Ok, parent);
    box.setTextFormat(Qt::PlainText); box.exec();
}

bool printSettings(QSettings& settings, ExportOptions* options, bool preview, QWidget* parent)
{
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("printSettingsDialog"));
    dialog.setWindowTitle(preview ? QObject::tr("Предварительный просмотр печати") : QObject::tr("Печать документа"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* tabs = new QTabWidget(&dialog);
    auto* basic = new QWidget(tabs);
    auto* form = new QFormLayout(basic);
    auto* font = new FontFamilyPicker(QStringLiteral("printFont"), basic);
    font->setText(settings.value(QStringLiteral("export/pdfFont"), QStringLiteral("DejaVu Serif")).toString());
    auto* mono = new FontFamilyPicker(QStringLiteral("printMonoFont"), basic, true);
    mono->setText(settings.value(QStringLiteral("export/pdfMonoFont"), QStringLiteral("DejaVu Sans Mono")).toString());
    auto* size = new QComboBox(basic);
    size->setObjectName(QStringLiteral("printFontSize"));
    for (const int points : {0, 10, 11, 12}) {
        size->addItem(points ? QObject::tr("%1 пт").arg(points) : QObject::tr("По умолчанию (12 пт)"), points);
    }
    size->setCurrentIndex(qMax(0, size->findData(static_cast<int>(PdfTextOptions::load(settings).size))));
    form->addRow(QObject::tr("Основной шрифт:"), font);
    form->addRow(QObject::tr("Шрифт кода:"), mono);
    form->addRow(QObject::tr("Размер текста:"), size);
    auto* page = new ExportPageWidget(settings, tabs);
    page->setForPrinting();
    auto* paragraph = new ExportParagraphWidget(settings, tabs);
    paragraph->setSupported(true, ExportParagraphWidget::Format::Print);
    auto* diagrams = new ExportDiagramWidget(settings, tabs);
    diagrams->setPaginationSupported(true);
    tabs->addTab(basic, QObject::tr("Шрифт"));
    tabs->addTab(page, QObject::tr("Страница"));
    tabs->addTab(paragraph, QObject::tr("Абзац"));
    tabs->addTab(diagrams, QObject::tr("Диаграммы"));
    layout->addWidget(tabs);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(preview ? QObject::tr("Просмотр") : QObject::tr("Далее…"));
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        options->page = page->options(); options->paragraph = paragraph->options();
        options->diagrams = diagrams->options();
        QString error;
        if (!options->page.isValid(&error) || !options->paragraph.isValid(&error)) {
            errorMessage(&dialog, error); return;
        }
        options->pdfFont = font->text(); options->pdfMonoFont = mono->text();
        options->pdfText.size = static_cast<PdfTextOptions::Size>(size->currentData().toInt());
        dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) { return false; }
    page->save(settings); paragraph->save(settings); diagrams->save(settings);
    options->pdfText.save(settings);
    settings.setValue(QStringLiteral("export/pdfFont"), options->pdfFont);
    settings.setValue(QStringLiteral("export/pdfMonoFont"), options->pdfMonoFont);
    return true;
}

void print(QTextDocument& document, QPrinter& printer, QWidget* parent)
{
    QPrintDialog dialog(&printer, parent);
    dialog.setObjectName(QStringLiteral("documentPrintDialog"));
    dialog.setOption(QAbstractPrintDialog::PrintSelection, false);
    dialog.setOption(QAbstractPrintDialog::PrintCurrentPage, false);
    dialog.setOption(QAbstractPrintDialog::PrintPageRange, true);
    if (dialog.exec() != QDialog::Accepted) { return; }
    QProgressDialog progress(QObject::tr("Печать документа…"), QObject::tr("Отмена"), 0, 0, parent);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0); progress.show();
    QString error;
    const bool success = DocumentPrinting::paint(document, printer, &error, [&] {
        QApplication::processEvents(); return progress.wasCanceled();
    });
    progress.reset(); progress.hide();
    if (!success && !error.isEmpty()) { errorMessage(parent, error); }
}
} // namespace

void showDocumentPrintDialog(QString source, QString sourcePath, QSettings& settings,
                             bool preview, QWidget* parent)
{
    ExportOptions options;
    if (!printSettings(settings, &options, preview, parent)) { return; }
    QTemporaryDir temporary;
    if (!temporary.isValid()) { errorMessage(parent, QObject::tr("Не удалось создать каталог подготовки печати.")); return; }
    DocumentPrinting::Preparation worker(source, sourcePath, temporary.path(), options, ToolPaths::read(settings).mermaid);
    QProgressDialog progress(QObject::tr("Подготовка документа к печати…"), QObject::tr("Отмена"), 0, 0, parent);
    progress.setObjectName(QStringLiteral("printPreparationProgress"));
    progress.setWindowTitle(QObject::tr("Печать документа"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    QEventLoop loop;
    QObject::connect(&worker, &QThread::finished, &loop, &QEventLoop::quit);
    bool cancelled = false;
    QObject::connect(&progress, &QProgressDialog::canceled, &loop, [&] {
        cancelled = true;
        worker.requestInterruption();
    });
    progress.show(); worker.start(); loop.exec(); worker.wait();
    progress.reset(); progress.hide();
    if (cancelled) { return; }
    if (!worker.document) {
        errorMessage(parent, worker.result.error.isEmpty() ? QObject::tr("Не удалось подготовить документ.") : worker.result.error);
        return;
    }
    if (!worker.result.warnings.isEmpty()) {
        QMessageBox warning(QMessageBox::Warning, QObject::tr("Замечания перед печатью"),
            QObject::tr("Документ подготовлен с замечаниями. Продолжить?"), QMessageBox::Yes | QMessageBox::No, parent);
        warning.setDefaultButton(QMessageBox::No);
        warning.setDetailedText(worker.result.warnings.join(QLatin1Char('\n')));
        if (warning.exec() != QMessageBox::Yes) { return; }
    }
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(sourcePath.isEmpty() ? QObject::tr("Документ Markdown") : QFileInfo(sourcePath).completeBaseName());
    printer.setPageLayout(DocumentPrinting::pageLayout(options.page));
    if (!preview) { print(*worker.document, printer, parent); return; }
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("documentPrintPreview"));
    dialog.setWindowTitle(QObject::tr("Предварительный просмотр печати"));
    dialog.resize(950, 750);
    auto* layout = new QVBoxLayout(&dialog);
    auto* toolbar = new QToolBar(&dialog);
    auto* view = new QPrintPreviewWidget(&printer, &dialog);
    view->setObjectName(QStringLiteral("printPreviewWidget"));
    QString failure;
    QObject::connect(view, &QPrintPreviewWidget::paintRequested, &dialog, [&](QPrinter* device) {
        QString error;
        failure.clear();
        if (!DocumentPrinting::paint(*worker.document, *device, &error, {}, true)) { failure = error; }
    });
    auto* printAction = toolbar->addAction(actionIcon(QStringLiteral("print")), QObject::tr("Печать…"));
    printAction->setObjectName(QStringLiteral("previewPrintAction"));
    QObject::connect(printAction, &QAction::triggered, &dialog, [&] { print(*worker.document, printer, &dialog); });
    QObject::connect(toolbar->addAction(QObject::tr("Страница…")), &QAction::triggered, &dialog, [&] {
        QPageSetupDialog setup(&printer, &dialog);
        if (setup.exec() == QDialog::Accepted) { view->updatePreview(); }
    });
    QObject::connect(toolbar->addAction(QObject::tr("−")), &QAction::triggered, view, [view] { view->zoomOut(); });
    QObject::connect(toolbar->addAction(QObject::tr("+")), &QAction::triggered, view, [view] { view->zoomIn(); });
    QObject::connect(toolbar->addAction(QObject::tr("По ширине")), &QAction::triggered, view, &QPrintPreviewWidget::fitToWidth);
    QObject::connect(toolbar->addAction(QObject::tr("Все страницы")), &QAction::triggered, view, [view] { view->setViewMode(QPrintPreviewWidget::AllPagesView); });
    layout->addWidget(toolbar); layout->addWidget(view);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
    if (!failure.isEmpty()) { errorMessage(parent, failure); }
}
