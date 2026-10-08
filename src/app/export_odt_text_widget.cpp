#include "export_odt_text_widget.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>

ExportOdtTextWidget::ExportOdtTextWidget(QSettings& settings, QWidget* parent) : QWidget(parent)
{
    auto* form = new QFormLayout(this);
    m_enabled = new QCheckBox(tr("Применить шрифт обычных абзацев ODT"), this);
    m_enabled->setObjectName(QStringLiteral("exportOdtTextEnabled"));
    form->addRow(m_enabled);
    m_family = new QLineEdit(this);
    m_family->setObjectName(QStringLiteral("exportOdtTextFamily"));
    m_family->setMaxLength(120);
    form->addRow(tr("Семейство:"), m_family);
    m_size = new QDoubleSpinBox(this);
    m_size->setObjectName(QStringLiteral("exportOdtTextSize"));
    m_size->setRange(8, 36);
    m_size->setDecimals(1);
    m_size->setSingleStep(0.5);
    m_size->setSuffix(tr(" пт"));
    form->addRow(tr("Кегль:"), m_size);
    m_note = new QLabel(tr("Только обычные абзацы верхнего уровня ODT. Заголовки, списки, цитаты, "
        "таблицы, блоки кода, рисунки и подписи не меняются. Настройки абзаца независимы. "
        "Шрифт должен быть установлен у читателя: он не встраивается, просмотрщик может его заменить. "
        "Для других форматов профиль сохраняется, но не применяется."), this);
    m_note->setWordWrap(true);
    form->addRow(m_note);
    setOptions(OdtTextOptions::load(settings));
    const auto notify = [this] { if (changed) { changed(); } };
    connect(m_enabled, &QCheckBox::toggled, this, [this, notify] { updateFields(); notify(); });
    connect(m_family, &QLineEdit::textChanged, this, notify);
    connect(m_size, &QDoubleSpinBox::valueChanged, this, notify);
}

OdtTextOptions ExportOdtTextWidget::options() const
{
    return {m_enabled->isChecked(), m_family->text(), m_size->value()};
}

void ExportOdtTextWidget::setOptions(const OdtTextOptions& options)
{
    const auto value = options.isValid() ? options : OdtTextOptions{};
    m_enabled->setChecked(value.enabled);
    m_family->setText(value.family);
    m_size->setValue(value.sizePt);
    updateFields();
}

void ExportOdtTextWidget::setSupported(bool supported)
{
    m_supported = supported;
    updateFields();
}

void ExportOdtTextWidget::updateFields()
{
    m_enabled->setEnabled(m_supported);
    m_family->setEnabled(m_supported && m_enabled->isChecked());
    m_size->setEnabled(m_supported && m_enabled->isChecked());
}

void ExportOdtTextWidget::save(QSettings& settings) const
{
    options().save(settings);
}
