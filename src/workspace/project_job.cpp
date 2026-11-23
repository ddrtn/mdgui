#include "project_job.h"
#include <QCoreApplication>
#include <QElapsedTimer>

ProjectJob::ProjectJob(Task task, QObject* owner)
    : QThread(owner ? owner : QCoreApplication::instance()), m_task(std::move(task))
{
    connect(this, &QThread::finished, this, &QObject::deleteLater);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        requestInterruption(); wait();
    });
}
ProjectJob::~ProjectJob() { requestInterruption(); wait(); }
void ProjectJob::run()
{
    QElapsedTimer elapsed;
    elapsed.start();
    bool first = true;
    m_task([this] { return isInterruptionRequested(); }, [this, &elapsed, &first](const QString& path, int checked) {
        if (first || elapsed.elapsed() >= 80) {
            first = false; elapsed.restart(); emit progress(path, checked);
        }
    });
}
