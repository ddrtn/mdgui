#include "recovery_dialog.h"
#include "document/document_recovery.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

QString chooseRecoveryEntry(DocumentRecovery& recovery, QWidget* parent, bool startup)
{
    QStringList warnings;
    const auto entries = recovery.pendingEntries(&warnings);
    if (!warnings.isEmpty()) {
        QMessageBox::warning(parent, QObject::tr("Восстановление документов"), warnings.join('\n'));
    }
    if (entries.isEmpty()) {
        if (!startup && warnings.isEmpty()) {
            QMessageBox::information(parent, QObject::tr("Восстановление документов"),
                                     QObject::tr("Черновиков для восстановления нет."));
        }
        return {};
    }
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("recoveryDialog"));
    dialog.setWindowTitle(QObject::tr("Восстановление документов"));
    dialog.resize(620, 340);
    auto* layout = new QVBoxLayout(&dialog);
    auto* description = new QLabel(QObject::tr(
        "Остались несохранённые черновики. Выберите документ для восстановления.\n"
        "Кнопка «Позже» сохраняет черновики для следующего открытия."), &dialog);
    description->setWordWrap(true);
    layout->addWidget(description);
    auto* list = new QListWidget(&dialog);
    list->setObjectName(QStringLiteral("recoveryEntries"));
    for (const auto& entry : entries) {
        const QString name = entry.filePath.isEmpty()
            ? QObject::tr("Безымянный документ") : entry.filePath;
        auto* item = new QListWidgetItem(name + QStringLiteral("\n")
            + QLocale().toString(entry.savedAt.toLocalTime(), QLocale::ShortFormat), list);
        item->setData(Qt::UserRole, entry.id);
        item->setToolTip(name);
    }
    list->setCurrentRow(0);
    layout->addWidget(list);
    auto* buttons = new QDialogButtonBox(&dialog);
    auto* restore = buttons->addButton(QObject::tr("Восстановить"), QDialogButtonBox::AcceptRole);
    restore->setObjectName(QStringLiteral("restoreDraftButton"));
    auto* remove = buttons->addButton(QObject::tr("Удалить…"), QDialogButtonBox::DestructiveRole);
    remove->setObjectName(QStringLiteral("removeDraftButton"));
    buttons->addButton(QObject::tr("Позже"), QDialogButtonBox::RejectRole);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
        auto* item = list->currentItem();
        if (!item || QMessageBox::question(&dialog, QObject::tr("Удаление черновика"),
            QObject::tr("Удалить выбранный черновик? Это действие нельзя отменить."),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
        QString error;
        if (!recovery.removePending(item->data(Qt::UserRole).toString(), &error)) {
            QMessageBox::warning(&dialog, QObject::tr("Удаление черновика"), error);
            return;
        }
        delete list->takeItem(list->row(item));
        if (list->count() == 0) {
            dialog.reject();
        }
    });
    return dialog.exec() == QDialog::Accepted && list->currentItem()
        ? list->currentItem()->data(Qt::UserRole).toString() : QString();
}
