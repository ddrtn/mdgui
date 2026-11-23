#include "attachment_dialog.h"
#include "document/document_session.h"
#include "workspace/workspace_controller.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

AttachmentDialog::AttachmentDialog(DocumentSession* document, WorkspaceController* workspace,
                                   bool project, QWidget* parent)
    : QDialog(parent), m_document(document), m_workspace(workspace), m_project(project),
      m_status(new QLabel(this)), m_results(new QTreeWidget(this)),
      m_locate(new QPushButton(tr("Перейти к ссылке"), this))
{
    setObjectName(QStringLiteral("attachmentCheckDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(project ? tr("Вложения проекта") : tr("Вложения документа"));
    resize(850, 430);
    auto* layout = new QVBoxLayout(this);
    m_status->setObjectName(QStringLiteral("attachmentCheckStatus"));
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);
    m_results->setObjectName(QStringLiteral("attachmentResults"));
    m_results->setHeaderLabels({tr("Документ"), tr("Строка"), tr("Ресурс"), tr("Проблема")});
    m_results->setRootIsDecorated(false);
    m_results->setUniformRowHeights(true);
    m_results->setSelectionMode(QAbstractItemView::SingleSelection);
    m_results->setEditTriggers(QAbstractItemView::NoEditTriggers);
    for (int column : {0, 1, 3}) { m_results->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents); }
    m_results->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    layout->addWidget(m_results, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* refresh = buttons->addButton(tr("Проверить снова"), QDialogButtonBox::ActionRole);
    refresh->setObjectName(QStringLiteral("refreshAttachments"));
    m_locate->setObjectName(QStringLiteral("locateAttachment"));
    buttons->addButton(m_locate, QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    connect(refresh, &QPushButton::clicked, this, &AttachmentDialog::refresh);
    connect(m_locate, &QPushButton::clicked, this, &AttachmentDialog::locate);
    connect(m_results, &QTreeWidget::itemActivated, this, [this] { locate(); });
    connect(m_results, &QTreeWidget::currentItemChanged, this,
            [this] { m_locate->setEnabled(m_results->currentItem()); });
    this->refresh();
}

void AttachmentDialog::refresh()
{
    m_results->clear();
    m_locate->setEnabled(false);
    m_report = m_project ? AttachmentCheck::project(m_workspace->rootPath(), m_document)
                         : AttachmentCheck::document(*m_document);
    const QDir base(m_project ? m_workspace->rootPath() : QFileInfo(m_document->filePath()).absolutePath());
    for (int i = 0; i < m_report.issues.size(); ++i) {
        const auto& issue = m_report.issues[i];
        auto* item = new QTreeWidgetItem(m_results, {base.relativeFilePath(issue.documentPath),
            QString::number(issue.line), issue.address, issue.problem});
        item->setData(0, Qt::UserRole, i);
        item->setToolTip(0, issue.documentPath);
        item->setToolTip(2, issue.targetPath);
    }
    const QString counts = tr("Проверено документов: %1. Найдено проблем: %2.")
        .arg(m_report.checkedFiles).arg(m_report.issues.size());
    m_status->setText(m_report.complete ? counts
        : tr("Проверка не завершена. %1\n%2").arg(counts, m_report.error));
}

void AttachmentDialog::locate()
{
    if (!m_results->currentItem()) { return; }
    const int index = m_results->currentItem()->data(0, Qt::UserRole).toInt();
    if (index < 0 || index >= m_report.issues.size()) { return; }
    const auto issue = m_report.issues[index];
    close();
    emit sourceRequested(issue.documentPath, issue.position, issue.length, issue.sourceHash);
}
