#include "project_replace_dialog.h"
#include "document/document_session.h"
#include "document/document_manager.h"
#include "workspace/project_job.h"
#include "workspace/workspace_controller.h"

#include <QCheckBox>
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

ProjectReplaceDialog::ProjectReplaceDialog(WorkspaceController* workspace, DocumentSession* document,
    const QString& journals, QWidget* parent, DocumentManager* documents)
    : QDialog(parent), m_workspace(workspace), m_document(document), m_documents(documents), m_journals(journals),
      m_query(new QLineEdit(this)), m_replacement(new QLineEdit(this)),
      m_case(new QCheckBox(tr("Учитывать регистр"), this)),
      m_words(new QCheckBox(tr("Только целые слова"), this)),
      m_status(new QLabel(this)), m_table(new QTreeWidget(this)), m_progress(new QProgressBar(this))
{
    setObjectName(QStringLiteral("projectReplaceDialog")); setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Замена текста в проекте")); resize(900, 500);
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    m_query->setObjectName(QStringLiteral("projectReplaceQuery")); m_query->setClearButtonEnabled(true);
    m_replacement->setObjectName(QStringLiteral("projectReplaceText")); m_replacement->setClearButtonEnabled(true);
    form->addRow(tr("Найти в исходном Markdown:"), m_query);
    form->addRow(tr("Заменить на (пусто — удалить):"), m_replacement);
    layout->addLayout(form);
    auto* options = new QHBoxLayout;
    m_case->setObjectName(QStringLiteral("projectReplaceCase"));
    m_words->setObjectName(QStringLiteral("projectReplaceWords"));
    options->addWidget(m_case); options->addWidget(m_words); options->addStretch(); layout->addLayout(options);
    m_status->setObjectName(QStringLiteral("projectReplaceStatus"));
    m_status->setTextFormat(Qt::PlainText); m_status->setWordWrap(true);
    m_status->setText(tr("Просмотрите замены во всех Markdown-файлах проекта. Изменяемые документы нужно закрыть."));
    layout->addWidget(m_status);
    m_table->setObjectName(QStringLiteral("projectReplaceChanges"));
    m_table->setHeaderLabels({tr("Документ / строка : столбец"), tr("Было"), tr("Стало")});
    m_table->setRootIsDecorated(false); m_table->setUniformRowHeights(true);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->header()->setSectionResizeMode(QHeaderView::Stretch);
    layout->addWidget(m_table, 1);
    m_progress->setRange(0, 0); m_progress->hide(); layout->addWidget(m_progress);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    m_prepare = buttons->addButton(tr("Предварительный просмотр"), QDialogButtonBox::ActionRole);
    m_prepare->setObjectName(QStringLiteral("prepareProjectReplacement"));
    m_apply = buttons->addButton(tr("Применить изменения…"), QDialogButtonBox::ActionRole);
    m_apply->setObjectName(QStringLiteral("applyProjectReplacement")); m_apply->setEnabled(false);
    m_cancel = buttons->addButton(tr("Отменить операцию"), QDialogButtonBox::ActionRole);
    m_cancel->setObjectName(QStringLiteral("cancelProjectReplacement")); m_cancel->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    connect(m_prepare, &QPushButton::clicked, this, &ProjectReplaceDialog::prepare);
    connect(m_apply, &QPushButton::clicked, this, &ProjectReplaceDialog::apply);
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        m_cancelRequested = true; if (m_job) { m_job->requestInterruption(); }
    });
    connect(m_query, &QLineEdit::textChanged, this, &ProjectReplaceDialog::invalidate);
    connect(m_replacement, &QLineEdit::textChanged, this, &ProjectReplaceDialog::invalidate);
    connect(m_case, &QCheckBox::toggled, this, &ProjectReplaceDialog::invalidate);
    connect(m_words, &QCheckBox::toggled, this, &ProjectReplaceDialog::invalidate);
    connect(document, &DocumentSession::filePathChanged, this, &ProjectReplaceDialog::invalidate);
    if (documents) {
        connect(documents, &DocumentManager::documentsChanged, this, &ProjectReplaceDialog::invalidate);
        connect(documents, &DocumentManager::sourceChanged, this, &ProjectReplaceDialog::invalidate);
    }
    connect(document->document(), &QTextDocument::contentsChanged, this, &ProjectReplaceDialog::invalidate);
    connect(workspace, &WorkspaceController::treeChanged, this, [this] {
        if (!m_plan.root.isEmpty() && m_plan.root != m_workspace->rootPath()) { invalidate(); }
    });
}

ProjectReplaceDialog::~ProjectReplaceDialog() { if (m_job) { m_job->requestInterruption(); } }
bool ProjectReplaceDialog::isBusy() const { return !m_job.isNull(); }
void ProjectReplaceDialog::closeEvent(QCloseEvent* event)
{
    if (m_job && m_writing) {
        m_closeWhenDone = true; m_job->requestInterruption(); event->ignore(); return;
    }
    if (m_job) { m_job->requestInterruption(); }
    QDialog::closeEvent(event);
}
void ProjectReplaceDialog::invalidate()
{
    if (m_writing) { return; }
    const bool prepared = m_prepared;
    m_prepared = false; m_apply->setEnabled(false);
    if (prepared && !isBusy()) {
        m_table->clear(); m_status->setText(tr("Исходные условия изменились. Подготовьте просмотр снова."));
    }
}
void ProjectReplaceDialog::progress(const QString& path, int count)
{
    m_status->setText(tr("Обработано файлов: %1\n%2").arg(count).arg(path));
}
void ProjectReplaceDialog::finished()
{
    m_job.clear(); m_writing = false;
    m_progress->hide(); m_cancel->setEnabled(false); m_prepare->setEnabled(true);
    m_query->setEnabled(true); m_replacement->setEnabled(true); m_case->setEnabled(true); m_words->setEnabled(true);
    if (windowModality() != Qt::NonModal) { hide(); setWindowModality(Qt::NonModal); show(); }
    if (m_closeWhenDone) { close(); }
}
void ProjectReplaceDialog::prepare()
{
    if (isBusy()) { return; }
    m_prepared = false; m_apply->setEnabled(false); m_table->clear(); m_cancelRequested = false;
    const ProjectReplace::Request request{m_workspace->rootPath(),
        {m_query->text(), m_case->isChecked(), m_words->isChecked()}, m_replacement->text(), {}};
    const QString active = m_document->filePath(), text = m_document->sourceText();
    const auto sources = m_documents ? m_documents->sources() : QMap<QString, QString>{{active, text}};
    auto result = std::make_shared<ProjectReplace::Plan>();
    auto blocked = std::make_shared<bool>(true);
    m_job = new ProjectJob([=](const auto& cancel, const auto& update) {
        *result = ProjectReplace::prepare(request, cancel, update);
        *blocked = !result->error.isEmpty();
        for (auto it = sources.cbegin(); it != sources.cend() && !*blocked; ++it) {
            *blocked = ProjectReplace::touches(*result, it.key(), it.value());
        }
    }, parentWidget());
    m_prepare->setEnabled(false); m_query->setEnabled(false); m_replacement->setEnabled(false);
    m_case->setEnabled(false); m_words->setEnabled(false);
    m_cancel->setEnabled(true); m_progress->show(); m_status->setText(tr("Подготовка просмотра…"));
    connect(m_job, &ProjectJob::progress, this, &ProjectReplaceDialog::progress);
    connect(m_job, &QThread::finished, this, [=, this] {
        finished(); m_plan = std::move(*result);
        if (m_cancelRequested) { m_plan.error = tr("Подготовка отменена."); }
        for (const auto& change : m_plan.changes) {
            auto* item = new QTreeWidgetItem(m_table,
                {QDir(request.root).relativeFilePath(change.path) + ':' + QString::number(change.line)
                    + ':' + QString::number(change.column), change.before, change.after});
            item->setToolTip(0, change.path); item->setToolTip(1, change.before); item->setToolTip(2, change.after);
        }
        m_prepared = request.root == m_workspace->rootPath() && active == m_document->filePath()
            && text == m_document->sourceText() && m_plan.error.isEmpty()
            && (!m_documents || sources == m_documents->sources());
        m_blocked = *blocked;
        m_status->setText(!m_plan.error.isEmpty() ? m_plan.error
            : !m_prepared ? tr("Условия изменились во время подготовки. Повторите просмотр.")
            : m_blocked ? tr("Замена затрагивает открытую вкладку. Сохраните его изменения/черновик, закройте файл и повторите просмотр.")
            : tr("Проверено файлов: %1. Изменяемых: %2. Замен: %3. Перед записью будут проверены версии и сохранены копии восстановления.")
                .arg(m_plan.checked.size()).arg(m_plan.files.size()).arg(m_plan.changes.size()));
        m_apply->setEnabled(m_prepared && !m_blocked && !m_plan.files.isEmpty());
    });
    m_job->start(QThread::LowPriority);
}
void ProjectReplaceDialog::apply()
{
    if (isBusy() || !m_prepared || m_blocked || m_plan.root != m_workspace->rootPath()) { return; }
    if (QMessageBox::question(this, tr("Заменить текст в проекте"),
        tr("Записать %1 просмотренных замен в %2 закрытых файлов? Исходные версии будут сохранены для отката.")
            .arg(m_plan.changes.size()).arg(m_plan.files.size()),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) { return; }
    if (!m_prepared) { return; }
    const auto plan = m_plan;
    const QString directory = m_journals, active = m_document->filePath();
    const QStringList protectedPaths = m_documents ? m_documents->sources().keys() : QStringList{active};
    auto result = std::make_shared<ProjectTransaction::Result>();
    m_job = new ProjectJob([=](const auto& cancel, const auto& update) {
        *result = ProjectTransaction::apply(plan, directory, active, cancel, update, {}, protectedPaths);
    }, parentWidget());
    m_writing = true; m_prepared = false; m_apply->setEnabled(false); m_prepare->setEnabled(false);
    m_query->setEnabled(false); m_replacement->setEnabled(false); m_case->setEnabled(false); m_words->setEnabled(false);
    m_cancel->setEnabled(true); m_progress->show(); hide(); setWindowModality(Qt::WindowModal); show();
    connect(m_job, &ProjectJob::progress, this, &ProjectReplaceDialog::progress);
    connect(m_job, &QThread::finished, this, [this, result] {
        finished();
        m_status->setText(result->success ? tr("Просмотренные замены сохранены. %1").arg(result->error)
            : tr("Замена не завершена: %1\nЖурнал: %2").arg(result->error, result->journal));
    });
    m_job->start(QThread::LowPriority);
}
