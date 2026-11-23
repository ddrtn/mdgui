#include "attachment_dialog.h"
#include "document/document_session.h"
#include "document/document_manager.h"
#include "workspace/workspace_controller.h"
#include "workspace/project_job.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QProgressBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <memory>

AttachmentDialog::AttachmentDialog(DocumentSession* document, WorkspaceController* workspace,
                                   bool project, QWidget* parent, DocumentManager* documents)
    : QDialog(parent), m_document(document), m_documents(documents), m_workspace(workspace), m_project(project),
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
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 0);
    layout->addWidget(m_progress);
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
    m_refresh = buttons->addButton(tr("Проверить снова"), QDialogButtonBox::ActionRole);
    m_refresh->setObjectName(QStringLiteral("refreshAttachments"));
    m_cancel = buttons->addButton(tr("Отменить проверку"), QDialogButtonBox::ActionRole);
    m_cancel->setObjectName(QStringLiteral("cancelAttachmentScan"));
    m_locate->setObjectName(QStringLiteral("locateAttachment"));
    buttons->addButton(m_locate, QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    connect(m_refresh, &QPushButton::clicked, this, &AttachmentDialog::refresh);
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        m_cancelled = true;
        if (m_job) { m_job->requestInterruption(); }
    });
    connect(m_locate, &QPushButton::clicked, this, &AttachmentDialog::locate);
    connect(m_results, &QTreeWidget::itemActivated, this, [this] { locate(); });
    connect(m_results, &QTreeWidget::currentItemChanged, this,
            [this] { m_locate->setEnabled(m_results->currentItem()); });
    this->refresh();
}

AttachmentDialog::~AttachmentDialog() { if (m_job) { m_job->requestInterruption(); } }
bool AttachmentDialog::isScanning() const { return !m_job.isNull(); }

void AttachmentDialog::refresh()
{
    if (m_job) { return; }
    m_results->clear();
    m_locate->setEnabled(false);
    m_refresh->setEnabled(false); m_cancel->setEnabled(true); m_progress->show();
    m_status->setText(tr("Проверка выполняется…"));
    m_cancelled = false;
    AttachmentCheck::Limits limits{20000, 4 * 1024 * 1024, 256 * 1024 * 1024, 10000};
    const AttachmentCheck::Request request{m_workspace->rootPath(), m_document->filePath(),
                                          m_document->sourceText(), m_project, limits,
                                          m_documents ? m_documents->sources() : QMap<QString, QString>()};
    const QString base = m_project ? request.root : QFileInfo(request.activePath).absolutePath();
    auto result = std::make_shared<AttachmentCheck::Report>();
    m_job = new ProjectJob([request, result](const auto& cancelled, const auto& progress) {
        *result = AttachmentCheck::run(request, cancelled, progress);
    }, parentWidget());
    connect(m_job, &ProjectJob::progress, this, [this](const QString& path, int checked) {
        m_status->setText(tr("Проверено документов: %1\n%2").arg(checked).arg(path));
    });
    connect(m_job, &QThread::finished, this, [this, result, request, base] {
        m_job.clear();
        m_report = std::move(*result);
        if (m_cancelled) { m_report.complete = false; m_report.cancelled = true; m_report.error = tr("Проверка отменена."); }
        if ((m_project && m_workspace->rootPath() != request.root)
            || (m_documents && request.openSources != m_documents->sources())
            || m_document->filePath() != request.activePath || m_document->sourceText() != request.activeText) {
            m_report.complete = false;
            m_report.error += tr("\nПроект или открытый документ изменился во время проверки. Проверьте снова.");
        }
        m_refresh->setEnabled(true); m_cancel->setEnabled(false); m_progress->hide();
        display(base);
        emit scanFinished();
    });
    m_job->start(QThread::LowPriority);
}

void AttachmentDialog::display(const QString& directory)
{
    const QDir base(directory);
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
