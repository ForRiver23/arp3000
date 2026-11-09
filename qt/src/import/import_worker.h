#ifndef ARP_IMPORT_WORKER_H
#define ARP_IMPORT_WORKER_H

#include "import_document.h"
#include "import_session.h"

#include <QObject>
#include <QThread>

namespace arp {
namespace import {

class ImportRunnerThread : public QThread {
    Q_OBJECT

public:
    ImportRunnerThread(ImportSession *session, const ImportDocument &document, QObject *parent = 0);

signals:
    void progress(int current, int total, const QString &message);
    void completed(bool ok, const QString &message);

protected:
    void run();

private:
    ImportSession *session_;
    ImportDocument document_;
};

class ImportWorkerController : public QObject {
    Q_OBJECT

public:
    explicit ImportWorkerController(ImportSession *session, QObject *parent = 0);
    ~ImportWorkerController();

    void start(const ImportDocument &document);
    void cancel();
    bool isRunning() const;

signals:
    void finished(bool ok, const QString &message);
    void progress(int current, int total, const QString &message);

private slots:
    void onCompleted(bool ok, const QString &message);
    void onProgress(int current, int total, const QString &message);

private:
    ImportSession *session_;
    ImportRunnerThread *thread_;
};

} // namespace import
} // namespace arp

#endif
