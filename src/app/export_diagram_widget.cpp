#include "export_diagram_widget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QSettings>

namespace {
bool settingBool(QSettings& settings, const QString& key, bool fallback)
{
    const QString value = settings.value(key, fallback).toString();
    if (value == QStringLiteral("true") || value == QStringLiteral("1")) {
        return true;
    }
    if (value == QStringLiteral("false") || value == QStringLiteral("0")) {
        return false;
    }
    return fallback;
}
} // namespace

ExportDiagramWidget::ExportDiagramWidget(QSettings& settings, QWidget* parent) : QWidget(parent)
{
    auto* form = new QFormLayout(this);
    m_dpi = new QComboBox(this);
    m_dpi->setObjectName(QStringLiteral("exportDiagramDpi"));
    m_dpi->addItem(tr("150 DPI"), 150);
    m_dpi->addItem(tr("300 DPI"), 300);
    const int dpi = settings.value(QStringLiteral("export/diagrams/dpi"), 150).toInt();
    m_dpi->setCurrentIndex(dpi == 300 ? 1 : 0);
    m_dark = new QCheckBox(tr("Тёмная тема изображений"), this);
    m_dark->setObjectName(QStringLiteral("exportDiagramDark"));
    m_dark->setChecked(settingBool(settings, QStringLiteral("export/diagrams/dark"), false));
    m_paginate = new QCheckBox(tr("Обзор и крупные фрагменты"), this);
    m_paginate->setObjectName(QStringLiteral("exportDiagramPaginate"));
    m_paginate->setChecked(settingBool(settings, QStringLiteral("export/diagrams/paginate"), true));
    m_keepSource = new QCheckBox(tr("Сохранить исходный Mermaid при ошибке"), this);
    m_keepSource->setObjectName(QStringLiteral("exportDiagramKeepSource"));
    m_keepSource->setChecked(settingBool(settings, QStringLiteral("export/diagrams/keepSourceOnError"), false));
    m_keepSource->setToolTip(tr("Экспорт может содержать код вместо схемы. Ошибки будут показаны "
                              "в предупреждении; исходный Markdown не изменяется."));
    auto* note = new QLabel(tr("PDF/XeLaTeX и ODT: подписи меньше 8 пт дополняются перекрывающимися "
        "фрагментами от 8 пт. Исходная схема и направление стрелок сохраняются. "
        "По умолчанию ошибка схемы останавливает экспорт. При сохранении исходного Mermaid "
        "результат может содержать код вместо изображения и предупреждение. "
        "Без разбиения — предупреждение о масштабе. "
        "EPUB/FB2: экранный ориентир 640×960 px, подписи фрагментов около 16,4 px. "
        "Читалка может менять масштаб; используйте увеличение изображения. Это не формат бумаги. "
        "Typst пока без разбиения. DPI применяется только к PNG; HTML использует SVG."), this);
    note->setWordWrap(true);
    form->addRow(tr("Качество PNG:"), m_dpi);
    form->addRow(m_dark);
    form->addRow(m_paginate);
    form->addRow(m_keepSource);
    form->addRow(note);
}

DiagramOptions ExportDiagramWidget::options() const
{
    auto result = storedOptions();
    if (!m_paginate->isEnabled()) { result.overflow = DiagramOptions::OverflowPolicy::Warn; }
    return result;
}

DiagramOptions ExportDiagramWidget::storedOptions() const
{
    DiagramOptions result;
    result.dpi = m_dpi->currentData().toInt();
    result.dark = m_dark->isChecked();
    result.keepSourceOnError = m_keepSource->isChecked();
    result.overflow = m_paginate->isChecked()
        ? DiagramOptions::OverflowPolicy::Paginate : DiagramOptions::OverflowPolicy::Warn;
    return result;
}

void ExportDiagramWidget::setOptions(const DiagramOptions& options)
{
    m_dpi->setCurrentIndex(m_dpi->findData(options.dpi));
    m_dark->setChecked(options.dark);
    m_paginate->setChecked(options.overflow != DiagramOptions::OverflowPolicy::Warn);
    m_keepSource->setChecked(options.keepSourceOnError);
}

void ExportDiagramWidget::setPaginationSupported(bool supported)
{
    m_paginate->setEnabled(supported);
}

void ExportDiagramWidget::reset()
{
    m_dpi->setCurrentIndex(0);
    m_dark->setChecked(false);
    m_paginate->setChecked(true);
    m_keepSource->setChecked(false);
}

void ExportDiagramWidget::save(QSettings& settings) const
{
    settings.setValue(QStringLiteral("export/diagrams/dpi"), m_dpi->currentData());
    settings.setValue(QStringLiteral("export/diagrams/dark"), m_dark->isChecked());
    settings.setValue(QStringLiteral("export/diagrams/paginate"), m_paginate->isChecked());
    settings.setValue(QStringLiteral("export/diagrams/keepSourceOnError"), m_keepSource->isChecked());
}
