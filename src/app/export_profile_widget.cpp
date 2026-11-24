#include "export_profile_widget.h"

#include <QAction>
#include <QComboBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

ExportProfileWidget::ExportProfileWidget(QSettings& settings, QWidget* parent)
    : QWidget(parent), m_settings(settings)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    auto* label = new QLabel(tr("Профиль:"), this);
    m_profiles = new QComboBox(this);
    m_profiles->setObjectName(QStringLiteral("exportNamedProfile"));
    m_profiles->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_profiles->setMinimumContentsLength(12);
    label->setBuddy(m_profiles);
    m_apply = new QPushButton(tr("Применить"), this);
    m_apply->setObjectName(QStringLiteral("exportProfileApply"));
    m_manage = new QPushButton(tr("Профили…"), this);
    auto* menu = new QMenu(m_manage);
    const auto createAction = [menu](const QString& text, const QString& name) {
        auto* result = menu->addAction(text);
        result->setObjectName(name);
        return result;
    };
    auto* create = createAction(tr("Сохранить как…"), QStringLiteral("exportProfileSaveAs"));
    m_update = createAction(tr("Обновить выбранный…"), QStringLiteral("exportProfileUpdate"));
    m_rename = createAction(tr("Переименовать…"), QStringLiteral("exportProfileRename"));
    m_remove = createAction(tr("Удалить…"), QStringLiteral("exportProfileDelete"));
    m_manage->setMenu(menu);
    row->addWidget(label);
    row->addWidget(m_profiles, 1);
    row->addWidget(m_apply);
    row->addWidget(m_manage);
    layout->addLayout(row);
    m_error = new QLabel(this);
    m_error->setWordWrap(true);
    layout->addWidget(m_error);
    setToolTip(tr("Профиль хранит оформление и формат, без заголовка, автора и путей. "
                  "Сохранение явно: отмена экспорта не удаляет уже сохранённый профиль."));
    connect(m_profiles, &QComboBox::currentIndexChanged, this, [this] {
        const bool selected = !m_profiles->currentData().toString().isEmpty();
        m_apply->setEnabled(selected);
        for (auto* action : {m_update, m_rename, m_remove}) { action->setEnabled(selected); }
    });
    connect(m_apply, &QPushButton::clicked, this, [this] {
        QString error;
        const auto profiles = ExportProfiles::load(m_settings, &error);
        if (!error.isEmpty()) { report(error); return; }
        for (const auto& profile : profiles) {
            if (profile.name == m_profiles->currentData().toString()) {
                if (apply) { apply(profile); }
                return;
            }
        }
        report(tr("Профиль больше не существует."));
        reload();
    });
    connect(create, &QAction::triggered, this, [this] { save(false); });
    connect(m_update, &QAction::triggered, this, [this] { save(true); });
    connect(m_rename, &QAction::triggered, this, [this] { rename(); });
    connect(m_remove, &QAction::triggered, this, [this] { remove(); });
    reload();
}

void ExportProfileWidget::reload(const QString& selected)
{
    QString error;
    const auto profiles = ExportProfiles::load(m_settings, &error);
    m_profiles->clear();
    m_profiles->addItem(tr("Выберите профиль"), QString());
    for (const auto& profile : profiles) { m_profiles->addItem(profile.name, profile.name); }
    const int index = m_profiles->findData(selected);
    m_profiles->setCurrentIndex(index < 0 ? 0 : index);
    m_manage->setEnabled(error.isEmpty());
    m_error->setText(error);
    m_error->setVisible(!error.isEmpty());
}

void ExportProfileWidget::report(const QString& error)
{
    QMessageBox::warning(this, tr("Профили экспорта"), error);
}

void ExportProfileWidget::save(bool replace)
{
    if (!capture) { return; }
    auto profile = capture();
    profile.name = m_profiles->currentData().toString();
    if (replace) {
        if (QMessageBox::question(this, tr("Обновление профиля"),
                tr("Заменить настройки профиля «%1» текущими?").arg(profile.name),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) { return; }
    } else {
        bool accepted = false;
        profile.name = QInputDialog::getText(this, tr("Сохранение профиля"), tr("Имя профиля:"),
            QLineEdit::Normal, {}, &accepted);
        if (!accepted) { return; }
    }
    QString error;
    if (!ExportProfiles::save(m_settings, profile, replace, &error)) { report(error); return; }
    reload(profile.name.trimmed().normalized(QString::NormalizationForm_C));
}

void ExportProfileWidget::rename()
{
    const auto name = m_profiles->currentData().toString();
    bool accepted = false;
    const auto newName = QInputDialog::getText(this, tr("Переименование профиля"), tr("Новое имя:"),
        QLineEdit::Normal, name, &accepted);
    if (!accepted) { return; }
    QString error;
    if (!ExportProfiles::rename(m_settings, name, newName, &error)) { report(error); return; }
    reload(newName.trimmed().normalized(QString::NormalizationForm_C));
}

void ExportProfileWidget::remove()
{
    const auto name = m_profiles->currentData().toString();
    if (QMessageBox::question(this, tr("Удаление профиля"), tr("Удалить профиль «%1»?").arg(name),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) { return; }
    QString error;
    if (!ExportProfiles::remove(m_settings, name, &error)) { report(error); return; }
    reload(); // Removing a saved profile does not reset the current export form.
}
