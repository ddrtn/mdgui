#pragma once

#include "page_options.h"
#include <QThread>
#include <functional>

namespace OdtStyles {
// Rewrite only styles.xml in a job-owned Pandoc ODT. No extraction, user styles,
// or source files are accepted. An error leaves the original ZIP unchanged.
QString apply(const QString& path, const PageOptions& page, int figures,
              const std::function<bool()>& cancelled);
}

class OdtStyleWorker : public QThread {
public:
    OdtStyleWorker(QString path, PageOptions page, int figures);
    QString error;

protected:
    void run() override;

private:
    QString m_path;
    PageOptions m_page;
    int m_figures;
};
