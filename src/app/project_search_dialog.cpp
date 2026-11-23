#include "project_search_dialog.h"
#include "document/document_session.h"
#include "document/document_manager.h"
#include "workspace/workspace_controller.h"
#include "workspace/project_job.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <memory>

ProjectSearchDialog::ProjectSearchDialog(WorkspaceController* workspace, DocumentSession* document,
    const TextSearch::Query& initial, QWidget* parent, DocumentManager* documents)
    : QDialog(parent), m_document(document), m_documents(documents), m_workspace(workspace), m_query(new QLineEdit(this)),
      m_case(new QCheckBox(tr("Учитывать регистр"), this)),
      m_words(new QCheckBox(tr("Только целые слова"), this)), m_status(new QLabel(this)),
      m_table(new QTreeWidget(this)), m_progress(new QProgressBar(this))
{
    setObjectName(QStringLiteral("projectSearchDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Поиск по проекту")); resize(900, 470);
    auto* layout = new QVBoxLayout(this);
    auto* queryRow = new QHBoxLayout;
    auto* label = new QLabel(tr("Найти в исходном Markdown:"), this);
    m_query->setObjectName(QStringLiteral("projectSearchInput")); label->setBuddy(m_query);
    m_query->setText(initial.text); m_query->setClearButtonEnabled(true);
    queryRow->addWidget(label); queryRow->addWidget(m_query, 1); layout->addLayout(queryRow);
    auto* options = new QHBoxLayout;
    m_case->setObjectName(QStringLiteral("projectSearchCase")); m_case->setChecked(initial.caseSensitive);
    m_words->setObjectName(QStringLiteral("projectSearchWords")); m_words->setChecked(initial.wholeWords);
    options->addWidget(m_case); options->addWidget(m_words); options->addStretch(); layout->addLayout(options);
    m_status->setObjectName(QStringLiteral("projectSearchStatus")); m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true); m_status->setText(tr("Введите текст для поиска. Файлы не изменяются."));
    layout->addWidget(m_status);
    m_table->setObjectName(QStringLiteral("projectSearchResults"));
    m_table->setHeaderLabels({tr("Документ"), tr("Строка"), tr("Столбец"), tr("Текст")});
    m_table->setRootIsDecorated(false); m_table->setUniformRowHeights(true);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->header()->setStretchLastSection(true);
    for (int i : {0, 1, 2}) { m_table->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents); }
    layout->addWidget(m_table, 1);
    m_progress->setRange(0, 0); m_progress->hide(); layout->addWidget(m_progress);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    m_search = buttons->addButton(tr("Найти"), QDialogButtonBox::ActionRole);
    m_search->setObjectName(QStringLiteral("startProjectSearch")); m_search->setDefault(true);
    m_cancel = buttons->addButton(tr("Отменить поиск"), QDialogButtonBox::ActionRole);
    m_cancel->setObjectName(QStringLiteral("cancelProjectSearch")); m_cancel->setEnabled(false);
    m_locate = buttons->addButton(tr("Перейти к совпадению"), QDialogButtonBox::ActionRole);
    m_locate->setObjectName(QStringLiteral("locateProjectMatch")); m_locate->setEnabled(false);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    connect(m_search, &QPushButton::clicked, this, &ProjectSearchDialog::search);
    connect(m_query, &QLineEdit::returnPressed, this, &ProjectSearchDialog::search);
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        m_cancelled = true; if (m_job) { m_job->requestInterruption(); }
    });
    connect(m_locate, &QPushButton::clicked, this, &ProjectSearchDialog::locate);
    connect(m_table, &QTreeWidget::itemActivated, this, [this] { locate(); });
    connect(m_table, &QTreeWidget::currentItemChanged, this,
        [this] { m_locate->setEnabled(!isSearching() && m_table->currentItem()); });
    const auto changed = [this] {
        if (isSearching()) { return; }
        m_table->clear(); m_locate->setEnabled(false);
        m_status->setText(tr("Условия поиска изменились. Нажмите «Найти»."));
    };
    connect(m_query, &QLineEdit::textChanged, this, changed);
    connect(m_case, &QCheckBox::toggled, this, changed);
    connect(m_words, &QCheckBox::toggled, this, changed);
    connect(workspace, &WorkspaceController::treeChanged, this, [this] {
        if (!m_root.isEmpty() && m_root != m_workspace->rootPath()) {
            if (m_job) { m_job->requestInterruption(); }
            m_table->clear(); m_locate->setEnabled(false);
            m_status->setText(tr("Открытый проект изменился. Повторите поиск."));
        }
    });
    m_query->selectAll(); m_query->setFocus();
}

ProjectSearchDialog::~ProjectSearchDialog() { if (m_job) { m_job->requestInterruption(); } }
bool ProjectSearchDialog::isSearching() const { return !m_job.isNull(); }

void ProjectSearchDialog::search()
{
    if (m_job) { return; }
    if (m_query->text().isEmpty() || m_workspace->rootPath().isEmpty()) {
        m_status->setText(tr("Откройте проект и введите текст для поиска.")); return;
    }
    const ProjectSearch::Request request{m_workspace->rootPath(), m_document->filePath(),
        m_document->sourceText(), {m_query->text(), m_case->isChecked(), m_words->isChecked()}, {},
        m_documents ? m_documents->sources() : QMap<QString, QString>()};
    m_root = request.root;
    m_table->clear(); m_locate->setEnabled(false); m_cancelled = false;
    m_search->setEnabled(false); m_query->setEnabled(false); m_case->setEnabled(false); m_words->setEnabled(false);
    m_cancel->setEnabled(true); m_progress->show(); m_status->setText(tr("Поиск выполняется…"));
    auto report = std::make_shared<ProjectSearch::Report>();
    m_job = new ProjectJob([request, report](const auto& cancelled, const auto& progress) {
        *report = ProjectSearch::run(request, cancelled, progress);
    }, parentWidget());
    connect(m_job, &ProjectJob::progress, this, [this](const QString& path, int files) {
        m_status->setText(tr("Проверено документов: %1\n%2").arg(files).arg(path));
    });
    connect(m_job, &QThread::finished, this, [this, request, report] {
        m_job.clear(); m_report = std::move(*report);
        if (m_cancelled) { m_report.complete = false; m_report.cancelled = true; m_report.error = tr("Поиск отменён."); }
        if (request.root != m_workspace->rootPath()) {
            m_report.matches.clear(); m_report.complete = false; m_report.error = tr("Открытый проект изменился. Повторите поиск.");
        } else if ((m_documents && request.openSources != m_documents->sources())
            || request.activePath != m_document->filePath() || request.activeText != m_document->sourceText()) {
            m_report.complete = false; m_report.error += tr("\nОткрытый документ изменился. Обновите результаты.");
        }
        const QDir root(request.root);
        for (int i = 0; i < m_report.matches.size(); ++i) {
            const auto& match = m_report.matches[i];
            auto* item = new QTreeWidgetItem(m_table, {root.relativeFilePath(match.path), QString::number(match.line),
                                                       QString::number(match.column), match.context});
            item->setData(0, Qt::UserRole, i); item->setToolTip(0, match.path); item->setToolTip(3, match.context);
        }
        m_search->setEnabled(true); m_query->setEnabled(true); m_case->setEnabled(true); m_words->setEnabled(true);
        m_cancel->setEnabled(false); m_progress->hide();
        const auto counts = tr("Проверено документов: %1. Совпадений: %2.").arg(m_report.checkedFiles).arg(m_report.matches.size());
        m_status->setText(m_report.complete ? counts : tr("Поиск не завершён. %1\n%2").arg(counts, m_report.error));
        emit searchFinished();
    });
    m_job->start(QThread::LowPriority);
}

void ProjectSearchDialog::locate()
{
    if (m_job || !m_table->currentItem()) { return; }
    if (m_root != m_workspace->rootPath()) {
        m_status->setText(tr("Открытый проект изменился. Повторите поиск.")); return;
    }
    const int index = m_table->currentItem()->data(0, Qt::UserRole).toInt();
    if (index < 0 || index >= m_report.matches.size()) { return; }
    const auto match = m_report.matches[index];
    close(); emit sourceRequested(match.path, match.start, match.length, match.sourceHash);
}
