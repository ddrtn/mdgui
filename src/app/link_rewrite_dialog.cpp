#include "link_rewrite_dialog.h"
#include "document/document_session.h"
#include "document/document_manager.h"
#include "workspace/workspace_controller.h"
#include "workspace/project_job.h"

#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QTextDocument>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <memory>

LinkRewriteDialog::LinkRewriteDialog(WorkspaceController* workspace, DocumentSession* document,
    const QString& journals, bool recovery, QWidget* parent, DocumentManager* documents)
    : QDialog(parent), m_workspace(workspace), m_document(document), m_documents(documents), m_journals(journals),
      m_recovery(recovery), m_old(new QLineEdit(this)), m_new(new QLineEdit(this)),
      m_status(new QLabel(this)), m_table(new QTreeWidget(this))
{
    setObjectName(recovery ? "linkRecoveryDialog" : "linkRewriteDialog");
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(recovery ? tr("Восстановление правки проекта") : tr("Исправление ссылок проекта"));
    resize(900, 480);
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    m_old->setObjectName(QStringLiteral("oldLinkPath"));
    m_new->setObjectName(QStringLiteral("newLinkPath"));
    if (!recovery) {
        form->addRow(tr("Старый путь от корня проекта:"), m_old);
        form->addRow(tr("Новый существующий путь:"), m_new);
        layout->addLayout(form);
    } else { delete form; m_old->hide(); m_new->hide(); }
    m_status->setObjectName(QStringLiteral("linkRewriteStatus"));
    m_status->setTextFormat(Qt::PlainText); m_status->setWordWrap(true);
    layout->addWidget(m_status);
    m_table->setObjectName(QStringLiteral("linkChanges"));
    m_table->setHeaderLabels(recovery ? QStringList{tr("Проект"), tr("Файлов"), tr("Журнал")}
        : QStringList{tr("Документ / строка"), tr("Было"), tr("Стало")});
    m_table->setRootIsDecorated(false); m_table->setUniformRowHeights(true);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->header()->setSectionResizeMode(QHeaderView::Stretch);
    layout->addWidget(m_table, 1);
    m_progress = new QProgressBar(this); m_progress->setRange(0, 0); m_progress->hide();
    layout->addWidget(m_progress);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    m_prepare = buttons->addButton(recovery ? tr("Обновить") : tr("Предварительный просмотр"), QDialogButtonBox::ActionRole);
    m_prepare->setObjectName(QStringLiteral("prepareLinkChanges"));
    m_apply = buttons->addButton(recovery ? tr("Восстановить выбранную операцию…") : tr("Применить изменения…"), QDialogButtonBox::ActionRole);
    m_apply->setObjectName(QStringLiteral("applyLinkChanges")); m_apply->setEnabled(false);
    m_cancel = buttons->addButton(tr("Отменить операцию"), QDialogButtonBox::ActionRole);
    m_cancel->setObjectName(QStringLiteral("cancelLinkChanges")); m_cancel->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    connect(m_prepare, &QPushButton::clicked, this, [this] { m_recovery ? refreshRecovery() : prepare(); });
    connect(m_apply, &QPushButton::clicked, this, [this] { m_recovery ? restore() : apply(); });
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        m_cancelRequested = true;
        if (m_job) { m_job->requestInterruption(); }
    });
    connect(m_old, &QLineEdit::textChanged, this, &LinkRewriteDialog::invalidate);
    connect(m_new, &QLineEdit::textChanged, this, &LinkRewriteDialog::invalidate);
    connect(document, &DocumentSession::filePathChanged, this, &LinkRewriteDialog::invalidate);
    if (documents) {
        connect(documents, &DocumentManager::documentsChanged, this, &LinkRewriteDialog::invalidate);
        connect(documents, &DocumentManager::sourceChanged, this, &LinkRewriteDialog::invalidate);
    }
    connect(document->document(), &QTextDocument::contentsChanged, this, &LinkRewriteDialog::invalidate);
    connect(workspace, &WorkspaceController::treeChanged, this, [this] {
        if (!m_plan.root.isEmpty() && m_plan.root != m_workspace->rootPath()) { invalidate(); }
    });
    connect(m_table, &QTreeWidget::currentItemChanged, this, [this] {
        if (m_recovery && !isBusy()) { m_apply->setEnabled(m_table->currentItem()); }
    });
    if (recovery) { refreshRecovery(); }
    else { m_status->setText(tr("Выберите пути и просмотрите все замены. Файлы и вложения не перемещаются.")); }
}

LinkRewriteDialog::~LinkRewriteDialog() { if (m_job) { m_job->requestInterruption(); } }
bool LinkRewriteDialog::isBusy() const { return !m_job.isNull(); }
void LinkRewriteDialog::closeEvent(QCloseEvent* event)
{
    if (m_job && m_writing) { m_closeWhenDone = true; m_job->requestInterruption(); event->ignore(); return; }
    QDialog::closeEvent(event);
}
void LinkRewriteDialog::invalidate()
{
    if (m_writing || m_recovery) { return; }
    const bool prepared = m_prepared;
    m_prepared = false; m_apply->setEnabled(false);
    if (prepared && !isBusy()) { m_status->setText(tr("Исходные условия изменились. Подготовьте просмотр снова.")); }
}
void LinkRewriteDialog::progress(const QString& path, int count)
{
    m_status->setText(tr("Обработано файлов: %1\n%2").arg(count).arg(path));
}
void LinkRewriteDialog::finished()
{
    m_job.clear(); m_writing = false;
    m_progress->hide(); m_cancel->setEnabled(false); m_prepare->setEnabled(true);
    m_old->setEnabled(true); m_new->setEnabled(true);
    hide(); setWindowModality(Qt::NonModal);
    if (!m_closeWhenDone) { show(); }
    if (m_closeWhenDone) { close(); }
}
void LinkRewriteDialog::prepare()
{
    if (isBusy()) { return; }
    m_prepared = false; m_apply->setEnabled(false); m_table->clear();
    m_cancelRequested = false;
    const QString root = m_workspace->rootPath(), old = m_old->text(), next = m_new->text();
    const QString active = m_document->filePath(), text = m_document->sourceText();
    const auto sources = m_documents ? m_documents->sources() : QMap<QString, QString>{{active, text}};
    auto result = std::make_shared<LinkRewrite::Plan>();
    auto blocked = std::make_shared<bool>(true);
    m_job = new ProjectJob([=](const auto& cancel, const auto& update) {
        *result = LinkRewrite::prepare(root, old, next, cancel, update);
        *blocked = !result->error.isEmpty();
        for (auto it = sources.cbegin(); it != sources.cend() && !*blocked; ++it) {
            *blocked = LinkRewrite::touches(*result, it.key(), it.value());
        }
    }, parentWidget());
    m_prepare->setEnabled(false); m_old->setEnabled(false); m_new->setEnabled(false);
    m_cancel->setEnabled(true); m_progress->show();
    connect(m_job, &ProjectJob::progress, this, &LinkRewriteDialog::progress);
    connect(m_job, &QThread::finished, this, [=, this] {
        finished(); m_plan = std::move(*result);
        if (m_cancelRequested) { m_plan.error = tr("Подготовка отменена."); }
        for (const auto& change : m_plan.changes) {
            new QTreeWidgetItem(m_table, {QDir(root).relativeFilePath(change.path) + ':' + QString::number(change.line),
                                          change.before, change.after});
        }
        m_prepared = root == m_workspace->rootPath() && active == m_document->filePath()
            && text == m_document->sourceText() && m_plan.error.isEmpty()
            && (!m_documents || sources == m_documents->sources());
        m_blocked = *blocked;
        m_status->setText(!m_plan.error.isEmpty() ? m_plan.error
            : !m_prepared ? tr("Условия изменились во время подготовки. Повторите просмотр.")
            : m_blocked ? tr("Правка затрагивает открытую вкладку. Сохраните его изменения/черновик, закройте файл и повторите просмотр.")
            : tr("Файлов: %1. Ссылок: %2. Перед записью будут проверены версии и сохранены копии восстановления.")
                .arg(m_plan.files.size()).arg(m_plan.changes.size()));
        m_apply->setEnabled(m_prepared && !m_blocked && !m_plan.files.isEmpty());
    });
    m_job->start(QThread::LowPriority);
}
void LinkRewriteDialog::apply()
{
    if (isBusy() || !m_prepared || m_plan.root != m_workspace->rootPath()
        || m_blocked) { return; }
    if (QMessageBox::question(this, tr("Применить правку ссылок"),
        tr("Записать просмотренные изменения в %1 файлов? Исходные версии будут сохранены для отката.")
            .arg(m_plan.files.size()), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) { return; }
    if (!m_prepared) { return; }
    const auto plan = m_plan;
    const QString directory = m_journals, active = m_document->filePath();
    const QStringList protectedPaths = m_documents ? m_documents->sources().keys() : QStringList{active};
    auto result = std::make_shared<LinkRewrite::Result>();
    m_job = new ProjectJob([=](const auto& cancel, const auto& update) {
        *result = LinkRewrite::apply(plan, directory, active, cancel, update, protectedPaths);
    }, parentWidget());
    m_writing = true; m_prepared = false; m_apply->setEnabled(false); m_prepare->setEnabled(false);
    m_cancel->setEnabled(true); m_progress->show(); hide(); setWindowModality(Qt::WindowModal); show();
    connect(m_job, &ProjectJob::progress, this, &LinkRewriteDialog::progress);
    connect(m_job, &QThread::finished, this, [this, result] {
        finished();
        m_status->setText(result->success ? tr("Просмотренные изменения сохранены. %1").arg(result->error)
            : tr("Правка не завершена: %1\nЖурнал: %2").arg(result->error, result->journal));
    });
    m_job->start(QThread::LowPriority);
}
void LinkRewriteDialog::refreshRecovery()
{
    m_table->clear(); m_apply->setEnabled(false);
    m_pending = ProjectTransaction::pending(m_journals);
    for (int i = 0; i < m_pending.size(); ++i) {
        const auto& pending = m_pending[i];
        auto* item = new QTreeWidgetItem(m_table, {pending.root, QString::number(pending.files), pending.id});
        item->setData(0, Qt::UserRole, i); item->setToolTip(2, pending.error);
    }
    m_status->setText(tr("Незавершённых операций: %1. Восстановление не перезапишет чужие изменения.").arg(m_pending.size()));
}
void LinkRewriteDialog::restore()
{
    if (isBusy() || !m_table->currentItem()) { return; }
    const auto entry = m_pending.value(m_table->currentItem()->data(0, Qt::UserRole).toInt());
    if (!entry.error.isEmpty()) { m_status->setText(entry.error); return; }
    const auto paths = m_documents ? m_documents->sources().keys() : QStringList{m_document->filePath()};
    bool open = false;
    for (const auto& path : paths) { if (path.startsWith(entry.root + '/')) { open = true; } }
    if (open) {
        m_status->setText(tr("Закройте документ этого проекта перед восстановлением.")); return;
    }
    if (QMessageBox::question(this, tr("Восстановить исходные версии"),
        tr("Восстановить исходные версии операции для проекта %1? Чужие изменения будут оставлены.").arg(entry.root),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) { return; }
    auto result = std::make_shared<LinkRewrite::Result>();
    const QString directory = m_journals;
    m_job = new ProjectJob([=](const auto&, const auto&) { *result = ProjectTransaction::recover(directory, entry.id); }, parentWidget());
    m_writing = true; m_apply->setEnabled(false); m_prepare->setEnabled(false); m_progress->show();
    m_cancel->setEnabled(false); hide(); setWindowModality(Qt::WindowModal); show();
    connect(m_job, &QThread::finished, this, [this, result] {
        finished(); refreshRecovery();
        m_status->setText(result->success ? tr("Исходные версии восстановлены, журнал очищен.")
                                        : tr("Восстановление не завершено: %1").arg(result->error));
    });
    m_job->start(QThread::LowPriority);
}
