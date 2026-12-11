#include "tool_paths_dialog.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

bool editToolPaths(const ToolPaths& initial, const std::function<QString(const ToolPaths&)>& apply, QWidget* parent)
{
    QDialog dialog(parent); dialog.setObjectName("toolPathsDialog");
    dialog.setWindowTitle(QObject::tr("Программы экспорта и Mermaid"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* note = new QLabel(QObject::tr("Пустое поле — автоматический поиск. Для своего файла укажите полный путь. "
        "Настройки применяются после сохранения; текущий экспорт или печать должны завершиться."));
    note->setWordWrap(true); layout->addWidget(note);
    auto* form = new QFormLayout; layout->addLayout(form);
    QList<QLineEdit*> fields;
    const QStringList labels = {"Pandoc", QObject::tr("PDF (xelatex / typst)"), "Mermaid (mmdr)"};
    const QStringList names = {"toolPandocPath", "toolPdfPath", "toolMermaidPath"};
    const QStringList values = {initial.pandoc, initial.pdfEngine, initial.mermaid};
    for (int i = 0; i < values.size(); ++i) {
        auto* row = new QHBoxLayout;
        auto* field = new QLineEdit(values[i], &dialog); field->setObjectName(names[i]);
        field->setPlaceholderText(QObject::tr("Автоматически")); field->setClearButtonEnabled(true);
        fields.append(field); row->addWidget(field);
        auto* browse = new QPushButton(QObject::tr("Выбрать…"), &dialog); row->addWidget(browse);
        QObject::connect(browse, &QPushButton::clicked, &dialog, [field, &dialog] {
            const auto path = QFileDialog::getOpenFileName(&dialog, QObject::tr("Исполняемый файл"), field->text());
            if (!path.isEmpty()) { field->setText(path); }
        });
        form->addRow(labels[i], row);
    }
    auto* error = new QLabel(&dialog); error->setObjectName("toolPathsError");
    error->setWordWrap(true); layout->addWidget(error);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const ToolPaths paths{fields[0]->text(), fields[1]->text(), fields[2]->text()};
        QString message = paths.validate();
        if (message.isEmpty()) { message = apply(paths); }
        if (!message.isEmpty()) { error->setText(message); return; }
        dialog.accept();
    });
    auto size = QSize(600, dialog.sizeHint().height());
    if (auto* screen = dialog.screen()) { size = size.boundedTo(screen->availableGeometry().size() - QSize(40, 40)); }
    dialog.resize(size);
    return dialog.exec() == QDialog::Accepted;
}
