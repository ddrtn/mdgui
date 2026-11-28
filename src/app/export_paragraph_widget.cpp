#include "export_paragraph_widget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QSettings>

ExportParagraphWidget::ExportParagraphWidget(QSettings& settings, QWidget* parent) : QWidget(parent)
{
    auto* form = new QFormLayout(this);
    m_enabled = new QCheckBox(tr("Применить параметры абзаца"), this);
    m_enabled->setObjectName(QStringLiteral("exportParagraphEnabled"));
    form->addRow(m_enabled);
    m_alignment = new QComboBox(this);
    m_alignment->setObjectName(QStringLiteral("exportParagraphAlignment"));
    m_alignment->addItems({tr("Слева"), tr("По ширине"), tr("По центру"), tr("Справа")});
    form->addRow(tr("Выравнивание:"), m_alignment);
    const auto field = [this, form](const QString& name, const QString& title,
                                    double minimum, double maximum, const QString& suffix) {
        auto* spin = new QDoubleSpinBox(this);
        spin->setObjectName(name);
        spin->setRange(minimum, maximum);
        spin->setDecimals(1);
        spin->setSingleStep(0.1);
        spin->setSuffix(suffix);
        form->addRow(title, spin);
        return spin;
    };
    m_firstLine = field(QStringLiteral("exportParagraphFirstLine"), tr("Первая строка:"), 0, 30, tr(" мм"));
    m_before = field(QStringLiteral("exportParagraphBefore"), tr("Перед абзацем:"), 0, 72, tr(" пт"));
    m_after = field(QStringLiteral("exportParagraphAfter"), tr("После абзаца:"), 0, 72, tr(" пт"));
    m_spacing = field(QStringLiteral("exportParagraphSpacing"), tr("Межстрочный множитель:"), 1, 3, {});
    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    m_note->setObjectName(QStringLiteral("exportParagraphNote"));
    form->addRow(m_note);

    ParagraphOptions paragraph;
    bool valid = true;
    const QString enabled = settings.value(QStringLiteral("export/paragraph/enabled"), false).toString().toLower();
    valid &= enabled == QStringLiteral("true") || enabled == QStringLiteral("false")
        || enabled == QStringLiteral("0") || enabled == QStringLiteral("1");
    paragraph.enabled = enabled == QStringLiteral("true") || enabled == QStringLiteral("1");
    bool alignmentOk = false;
    paragraph.alignment = static_cast<ParagraphOptions::Alignment>(settings.value(
        QStringLiteral("export/paragraph/alignment"), 0).toInt(&alignmentOk));
    valid &= alignmentOk;
    const auto number = [&settings, &valid](const QString& name, double fallback) {
        bool ok = false;
        const double value = settings.value(QStringLiteral("export/paragraph/") + name, fallback).toDouble(&ok);
        valid &= ok;
        return value;
    };
    paragraph.firstLineMm = number(QStringLiteral("firstLineMm"), paragraph.firstLineMm);
    paragraph.beforePt = number(QStringLiteral("beforePt"), paragraph.beforePt);
    paragraph.afterPt = number(QStringLiteral("afterPt"), paragraph.afterPt);
    paragraph.lineSpacing = number(QStringLiteral("lineSpacing"), paragraph.lineSpacing);
    setOptions(valid && paragraph.isValid() ? paragraph : ParagraphOptions{});
    const auto notify = [this] { if (changed) { changed(); } };
    connect(m_enabled, &QCheckBox::toggled, this, [this, notify] { updateFields(); notify(); });
    connect(m_alignment, &QComboBox::currentIndexChanged, this, notify);
    for (auto* spin : {m_firstLine, m_before, m_after, m_spacing}) {
        connect(spin, &QDoubleSpinBox::valueChanged, this, notify);
    }
}

ParagraphOptions ExportParagraphWidget::options() const
{
    ParagraphOptions result;
    result.enabled = m_enabled->isChecked();
    result.alignment = static_cast<ParagraphOptions::Alignment>(m_alignment->currentIndex());
    result.firstLineMm = m_firstLine->value();
    result.beforePt = m_before->value();
    result.afterPt = m_after->value();
    result.lineSpacing = m_spacing->value();
    return result;
}

void ExportParagraphWidget::setOptions(const ParagraphOptions& paragraph)
{
    const auto value = paragraph.isValid() ? paragraph : ParagraphOptions{};
    m_enabled->setChecked(value.enabled);
    m_alignment->setCurrentIndex(static_cast<int>(value.alignment));
    m_firstLine->setValue(value.firstLineMm);
    m_before->setValue(value.beforePt);
    m_after->setValue(value.afterPt);
    m_spacing->setValue(value.lineSpacing);
    updateFields();
}

void ExportParagraphWidget::setSupported(bool supported, Format format)
{
    m_supported = supported;
    m_format = format;
    updateFields();
}

void ExportParagraphWidget::updateFields()
{
    m_enabled->setEnabled(m_supported);
    const bool enabled = m_supported && m_enabled->isChecked();
    m_alignment->setEnabled(enabled);
    for (auto* field : {m_firstLine, m_before, m_after, m_spacing}) {
        field->setEnabled(enabled);
    }
    m_note->setText(m_supported
        ? (m_format == Format::Epub ? tr("EPUB: обычные абзацы, в том числе в главах. "
                     "Списки, цитаты, таблицы, код, рисунки и подписи не меняются. "
                     "Читалка может переопределять стили; бумага и поля не применяются. "
                     "Если выключено, сохраняется оформление Pandoc.")
                 : m_format == Format::Odt ? tr("ODT: отдельный стиль обычных абзацев верхнего уровня. "
                     "Списки, цитаты, таблицы, код, рисунки и подписи не меняются. "
                     "Интервалы и переносы зависят от просмотрщика. "
                     "Если выключено, сохраняется оформление Pandoc.")
                 : m_format == Format::Print ? tr("Параметры применяются к обычным абзацам. "
                     "Заголовки, списки, цитаты, таблицы, код, рисунки и подписи сохраняют своё оформление. "
                     "Отключите профиль, чтобы использовать стандартные интервалы печати.")
                 : m_format == Format::Pdf ? tr("PDF/XeLaTeX: обычные абзацы верхнего уровня. Профиль локален, "
                     "длинный абзац может переноситься на следующую страницу. "
                     "Списки, цитаты, таблицы, код, рисунки и подписи не меняются. "
                     "Если выключено, сохраняется оформление Pandoc.")
                 : tr("HTML: обычные абзацы верхнего уровня, при просмотре и печати. "
             "Списки, цитаты, таблицы, код и абзацы с изображениями не меняются. "
             "Если выключено, сохраняется оформление Pandoc. Просмотрщик может менять стили."))
        : tr("Параметры абзаца пока поддерживаются для HTML, ODT, EPUB и PDF/XeLaTeX. Для этого формата/движка "
             "профиль не применяется; сохранённые значения остаются для поддерживаемого экспорта."));
}

void ExportParagraphWidget::save(QSettings& settings) const
{
    const auto paragraph = options();
    settings.setValue(QStringLiteral("export/paragraph/enabled"), paragraph.enabled);
    settings.setValue(QStringLiteral("export/paragraph/alignment"), static_cast<int>(paragraph.alignment));
    settings.setValue(QStringLiteral("export/paragraph/firstLineMm"), paragraph.firstLineMm);
    settings.setValue(QStringLiteral("export/paragraph/beforePt"), paragraph.beforePt);
    settings.setValue(QStringLiteral("export/paragraph/afterPt"), paragraph.afterPt);
    settings.setValue(QStringLiteral("export/paragraph/lineSpacing"), paragraph.lineSpacing);
}
