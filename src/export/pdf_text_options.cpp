#include "pdf_text_options.h"

#include <QSettings>
#include <QVariant>

bool PdfTextOptions::isValid(QString* error) const
{
    const bool valid = size == Size::Default || size == Size::Pt10
        || size == Size::Pt11 || size == Size::Pt12;
    if (!valid && error) {
        *error = QStringLiteral("Кегль PDF: выберите стандартный размер или 10, 11, 12 пт.");
    }
    return valid;
}

PdfTextOptions PdfTextOptions::load(const QSettings& settings)
{
    // Parse a canonical integer, not a rounded double or loosely converted bool.
    const QString value = settings.value(QStringLiteral("export/pdfSizePt"), 0).toString();
    for (const auto size : {Size::Default, Size::Pt10, Size::Pt11, Size::Pt12}) {
        if (value == QString::number(static_cast<int>(size))) {
            return {size};
        }
    }
    return {};
}

void PdfTextOptions::save(QSettings& settings) const
{
    settings.setValue(QStringLiteral("export/pdfSizePt"),
                      isValid() ? static_cast<int>(size) : 0);
}
