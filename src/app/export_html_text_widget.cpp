#include "export_html_text_widget.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>

ExportHtmlTextWidget::ExportHtmlTextWidget(QSettings& settings, QWidget* parent) : QWidget(parent)
{
    auto* form = new QFormLayout(this);
    m_enabled = new QCheckBox(tr("Применить шрифт обычных абзацев HTML"), this);
    m_enabled->setObjectName(QStringLiteral("exportHtmlTextEnabled"));
    form->addRow(m_enabled);
    m_family = new QLineEdit(this);
    m_family->setObjectName(QStringLiteral("exportHtmlTextFamily"));
    m_family->setMaxLength(120);
    form->addRow(tr("Семейство:"), m_family);
    m_size = new QDoubleSpinBox(this);
    m_size->setObjectName(QStringLiteral("exportHtmlTextSize"));
    m_size->setRange(8, 36);
    m_size->setDecimals(1);
    m_size->setSingleStep(0.5);
    m_size->setSuffix(tr(" пт"));
    form->addRow(tr("Кегль:"), m_size);
    auto* note = new QLabel(tr("Только обычные абзацы верхнего уровня HTML, при просмотре и печати. "
        "Заголовки, списки, цитаты, таблицы, блоки кода, рисунки и подписи не меняются. "
        "Inline-code сохраняет своё семейство, но может наследовать кегль. Настройки абзаца независимы. "
        "Шрифт не встраивается: он должен быть установлен у читателя; просмотрщик может его заменить. "
        "Для других форматов профиль сохраняется, но не применяется."), this);
    note->setWordWrap(true);
    form->addRow(note);
    setOptions(HtmlTextOptions::load(settings));
    const auto notify = [this] { if (changed) { changed(); } };
    connect(m_enabled, &QCheckBox::toggled, this, [this, notify] { updateFields(); notify(); });
    connect(m_family, &QLineEdit::textChanged, this, notify);
    connect(m_size, &QDoubleSpinBox::valueChanged, this, notify);
}

HtmlTextOptions ExportHtmlTextWidget::options() const
{
    return {m_enabled->isChecked(), m_family->text(), m_size->value()};
}

void ExportHtmlTextWidget::setOptions(const HtmlTextOptions& options)
{
    const auto value = options.isValid() ? options : HtmlTextOptions{};
    m_enabled->setChecked(value.enabled);
    m_family->setText(value.family);
    m_size->setValue(value.sizePt);
    updateFields();
}

void ExportHtmlTextWidget::setSupported(bool supported)
{
    m_supported = supported;
    updateFields();
}

void ExportHtmlTextWidget::updateFields()
{
    m_enabled->setEnabled(m_supported);
    m_family->setEnabled(m_supported && m_enabled->isChecked());
    m_size->setEnabled(m_supported && m_enabled->isChecked());
}

void ExportHtmlTextWidget::save(QSettings& settings) const
{
    options().save(settings);
}
