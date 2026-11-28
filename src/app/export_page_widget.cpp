#include "export_page_widget.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QSettings>

ExportPageWidget::ExportPageWidget(QSettings& settings, QWidget* parent) : QWidget(parent)
{
    auto* layout = new QFormLayout(this);
    m_paper = new QComboBox(this);
    m_paper->setObjectName(QStringLiteral("exportPaper"));
    m_paper->addItems({QStringLiteral("A4"), QStringLiteral("A3"), QStringLiteral("A5"),
                      QStringLiteral("Letter"), tr("Пользовательский")});
    m_orientation = new QComboBox(this);
    m_orientation->setObjectName(QStringLiteral("exportOrientation"));
    m_orientation->addItems({tr("Книжная"), tr("Альбомная")});
    layout->addRow(tr("Размер:"), m_paper);
    layout->addRow(tr("Ориентация:"), m_orientation);
    const auto field = [this, layout](const QString& name, const QString& title,
                                      double minimum, double maximum) {
        auto* spin = new QDoubleSpinBox(this);
        spin->setObjectName(name);
        spin->setRange(minimum, maximum);
        spin->setDecimals(1);
        spin->setSuffix(tr(" мм"));
        layout->addRow(title, spin);
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this] { updateArea(); });
        return spin;
    };
    m_width = field(QStringLiteral("exportPageWidth"), tr("Ширина до поворота:"), 50, 500);
    m_height = field(QStringLiteral("exportPageHeight"), tr("Высота до поворота:"), 50, 500);
    m_left = field(QStringLiteral("exportMarginLeft"), tr("Левое поле:"), 0, 100);
    m_right = field(QStringLiteral("exportMarginRight"), tr("Правое поле:"), 0, 100);
    m_top = field(QStringLiteral("exportMarginTop"), tr("Верхнее поле:"), 0, 100);
    m_bottom = field(QStringLiteral("exportMarginBottom"), tr("Нижнее поле:"), 0, 100);
    m_area = new QLabel(this);
    m_area->setWordWrap(true);
    m_area->setObjectName(QStringLiteral("exportPageArea"));
    layout->addRow(m_area);

    PageOptions page;
    bool validSettings = true;
    const auto number = [&settings, &validSettings](const QString& key, double fallback) {
        bool ok = false;
        const double value = settings.value(QStringLiteral("export/page/") + key, fallback).toDouble(&ok);
        validSettings &= ok;
        return value;
    };
    bool paperOk = false;
    page.paper = static_cast<PageOptions::Paper>(settings.value(QStringLiteral("export/page/paper"), 0).toInt(&paperOk));
    validSettings &= paperOk;
    const QString orientation = settings.value(QStringLiteral("export/page/landscape"), false).toString().toLower();
    validSettings &= orientation == QStringLiteral("true") || orientation == QStringLiteral("false")
        || orientation == QStringLiteral("0") || orientation == QStringLiteral("1");
    page.landscape = orientation == QStringLiteral("true") || orientation == QStringLiteral("1");
    page.widthMm = number(QStringLiteral("width"), 210);
    page.heightMm = number(QStringLiteral("height"), 297);
    page.leftMm = number(QStringLiteral("left"), 25);
    page.rightMm = number(QStringLiteral("right"), 25);
    page.topMm = number(QStringLiteral("top"), 25);
    page.bottomMm = number(QStringLiteral("bottom"), 25);
    setOptions(validSettings && page.isValid() ? page : PageOptions{});
    connect(m_paper, &QComboBox::currentIndexChanged, this, [this] { updateArea(); });
    connect(m_orientation, &QComboBox::currentIndexChanged, this, [this] { updateArea(); });
}

PageOptions ExportPageWidget::options() const
{
    PageOptions page;
    page.paper = static_cast<PageOptions::Paper>(m_paper->currentIndex());
    page.landscape = m_orientation->currentIndex() == 1;
    page.widthMm = m_width->value();
    page.heightMm = m_height->value();
    page.leftMm = m_left->value();
    page.rightMm = m_right->value();
    page.topMm = m_top->value();
    page.bottomMm = m_bottom->value();
    return page;
}

void ExportPageWidget::setOptions(const PageOptions& page)
{
    m_paper->setCurrentIndex(static_cast<int>(page.paper));
    m_orientation->setCurrentIndex(page.landscape ? 1 : 0);
    m_width->setValue(page.widthMm);
    m_height->setValue(page.heightMm);
    m_left->setValue(page.leftMm);
    m_right->setValue(page.rightMm);
    m_top->setValue(page.topMm);
    m_bottom->setValue(page.bottomMm);
    updateArea();
}

void ExportPageWidget::updateArea()
{
    const auto page = options();
    const bool custom = page.paper == PageOptions::Paper::Custom;
    m_width->setEnabled(custom);
    m_height->setEnabled(custom);
    QString error;
    const QSizeF area = page.contentSizeMm();
    m_area->setText(page.isValid(&error)
        ? (m_printing ? tr("Область текста: %1 × %2 мм. Диалог принтера может изменить бумагу и поля. "
                          "После изменения страницы проверьте размещение в предварительном просмотре.")
                     : tr("Область текста: %1 × %2 мм. PDF/XeLaTeX резервирует под подпись "
             "20 мм, ODT — 36 мм под подпись и нижний колонтитул. HTML применяет страницу только при печати; "
             "диалог печати может переопределить её."))
              .arg(area.width(), 0, 'f', 1).arg(area.height(), 0, 'f', 1)
        : error);
    if (changed) {
        changed();
    }
}

void ExportPageWidget::setForPrinting()
{
    m_printing = true;
    updateArea();
}

void ExportPageWidget::save(QSettings& settings) const
{
    const auto page = options();
    settings.setValue(QStringLiteral("export/page/paper"), static_cast<int>(page.paper));
    settings.setValue(QStringLiteral("export/page/landscape"), page.landscape);
    settings.setValue(QStringLiteral("export/page/width"), page.widthMm);
    settings.setValue(QStringLiteral("export/page/height"), page.heightMm);
    settings.setValue(QStringLiteral("export/page/left"), page.leftMm);
    settings.setValue(QStringLiteral("export/page/right"), page.rightMm);
    settings.setValue(QStringLiteral("export/page/top"), page.topMm);
    settings.setValue(QStringLiteral("export/page/bottom"), page.bottomMm);
}
