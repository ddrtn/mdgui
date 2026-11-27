#pragma once

#include "page_options.h"
#include "paragraph_options.h"
#include "odt_text_options.h"
#include "odt_math.h"
#include <QThread>
#include <functional>

namespace OdtStyles {
// Rewrite only styles.xml in a job-owned Pandoc ODT. No extraction, user styles,
// or source files are accepted. An error leaves the original ZIP unchanged.
QString apply(const QString& path, const PageOptions& page, int figures,
              const std::function<bool()>& cancelled, const ParagraphOptions& paragraph = {},
              const OdtTextOptions& text = {}, int expectedTextSpans = -1);
}

class OdtStyleWorker : public QThread {
public:
    OdtStyleWorker(QString path, PageOptions page, int figures, ParagraphOptions paragraph = {},
                   OdtTextOptions text = {}, int expectedTextSpans = -1,
                   QList<OdtMathFormula> math = {}, QByteArray sourceSha256 = {});
    QString error;
    QStringList warnings;

protected:
    void run() override;

private:
    QString m_path;
    PageOptions m_page;
    ParagraphOptions m_paragraph;
    OdtTextOptions m_text;
    int m_expectedTextSpans;
    int m_figures;
    QList<OdtMathFormula> m_math;
    QByteArray m_sourceSha256;
};
