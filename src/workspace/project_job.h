#pragma once

#include "project_files.h"
#include <QThread>

// Owns a value-only task. Closing its GUI requests cancellation without waiting;
// application shutdown joins any remaining bounded parser/file operation.
class ProjectJob : public QThread {
    Q_OBJECT
public:
    using Progress = std::function<void(const QString&, int)>;
    using Task = std::function<void(const ProjectFiles::Cancel&, const Progress&)>;
    explicit ProjectJob(Task task, QObject* owner = nullptr);
    ~ProjectJob() override;
signals:
    void progress(const QString& path, int checked);
protected:
    void run() override;
private:
    Task m_task;
};
