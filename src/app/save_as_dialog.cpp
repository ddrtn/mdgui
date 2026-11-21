#include "save_as_dialog.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QRadioButton>
#include <QVBoxLayout>

std::optional<DocumentSaveAs::Mode> chooseSaveAsMode(const QList<DocumentLinks::Link>& links,
                                                   QWidget* parent)
{
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("saveAsLinksDialog"));
    dialog.setWindowTitle(QObject::tr("Ссылки при сохранении"));
    dialog.resize(620, 360);
    auto* layout = new QVBoxLayout(&dialog);
    auto* label = new QLabel(QObject::tr(
        "Документ сохраняется в другой каталог. Выберите, как сохранить локальные ссылки."), &dialog);
    label->setWordWrap(true);
    layout->addWidget(label);
    auto* rebase = new QRadioButton(QObject::tr("Пересчитать ссылки на прежние файлы"), &dialog);
    rebase->setObjectName(QStringLiteral("saveAsRebase"));
    rebase->setChecked(true);
    layout->addWidget(rebase);
    auto* copy = new QRadioButton(QObject::tr("Скопировать вложения к новому документу"), &dialog);
    copy->setObjectName(QStringLiteral("saveAsCopy"));
    layout->addWidget(copy);
    auto* explanation = new QLabel(QObject::tr(
        "Картинки будут скопированы в images/, остальные вложения — в attachments/. "
        "Ссылки на каталоги, Markdown и HTML останутся ссылками на прежние документы."), &dialog);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    auto* list = new QListWidget(&dialog);
    for (const auto& link : links) { list->addItem(link.url.toDisplayString()); }
    layout->addWidget(list);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) { return {}; }
    return copy->isChecked() ? DocumentSaveAs::Mode::CopyAttachments : DocumentSaveAs::Mode::Rebase;
}
