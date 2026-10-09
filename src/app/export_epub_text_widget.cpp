#include "export_epub_text_widget.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>

ExportEpubTextWidget::ExportEpubTextWidget(QSettings& settings, QWidget* parent) : QWidget(parent)
{
    auto* form = new QFormLayout(this);
    m_enabled = new QCheckBox(tr("Применить шрифт обычных абзацев EPUB"), this);
    m_enabled->setObjectName(QStringLiteral("exportEpubTextEnabled"));
    form->addRow(m_enabled);
    m_family = new QLineEdit(this);
    m_family->setObjectName(QStringLiteral("exportEpubTextFamily"));
    m_family->setMaxLength(120);
    form->addRow(tr("Семейство:"), m_family);
    m_size = new QDoubleSpinBox(this);
    m_size->setObjectName(QStringLiteral("exportEpubTextSize"));
    m_size->setRange(8, 36);
    m_size->setDecimals(1);
    m_size->setSingleStep(0.5);
    m_size->setSuffix(tr(" пт"));
    form->addRow(tr("Кегль:"), m_size);
    auto* note = new QLabel(tr("Только обычные абзацы верхнего уровня во всех главах EPUB. "
        "Заголовки, списки, цитаты, таблицы, блоки кода, рисунки и подписи не меняются. "
        "Inline-code сохраняет своё семейство, но может наследовать кегль. Настройки абзаца независимы. "
        "Шрифт не встраивается. Читалка может заменить семейство и размер: это рекомендация CSS, "
        "а не гарантированный физический кегль на устройстве. Бумага и поля не применяются. "
        "Для других форматов профиль сохраняется, но не применяется."), this);
    note->setObjectName(QStringLiteral("exportEpubTextNote"));
    note->setWordWrap(true);
    form->addRow(note);
    setOptions(EpubTextOptions::load(settings));
    const auto notify = [this] { if (changed) { changed(); } };
    connect(m_enabled, &QCheckBox::toggled, this, [this, notify] { updateFields(); notify(); });
    connect(m_family, &QLineEdit::textChanged, this, notify);
    connect(m_size, &QDoubleSpinBox::valueChanged, this, notify);
}

EpubTextOptions ExportEpubTextWidget::options() const
{
    return {m_enabled->isChecked(), m_family->text(), m_size->value()};
}

void ExportEpubTextWidget::setOptions(const EpubTextOptions& options)
{
    const auto value = options.isValid() ? options : EpubTextOptions{};
    m_enabled->setChecked(value.enabled);
    m_family->setText(value.family);
    m_size->setValue(value.sizePt);
    updateFields();
}

void ExportEpubTextWidget::setSupported(bool supported)
{
    m_supported = supported;
    updateFields();
}

void ExportEpubTextWidget::updateFields()
{
    m_enabled->setEnabled(m_supported);
    m_family->setEnabled(m_supported && m_enabled->isChecked());
    m_size->setEnabled(m_supported && m_enabled->isChecked());
}

void ExportEpubTextWidget::save(QSettings& settings) const
{
    options().save(settings);
}
