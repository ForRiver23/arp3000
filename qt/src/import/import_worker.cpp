#include "import_worker.h"
#include "import_translate.h"

namespace arp {
namespace import {

ImportRunnerThread::ImportRunnerThread(ImportSession *session, const ImportDocument &document, QObject *parent)
    : QThread(parent)
    , session_(session)
    , document_(document)
{
    if (session_ != 0) {
        connect(session_, SIGNAL(progressChanged(int,int,QString)), this, SIGNAL(progress(int,int,QString)));
    }
}

void ImportRunnerThread::run()
{
    QString error;
    const bool ok = session_->applyDocument(document_, &error);
    emit completed(ok, ok ? importTr("导入成功") : error);
}

ImportWorkerController::ImportWorkerController(ImportSession *session, QObject *parent)
    : QObject(parent)
    , session_(session)
    , thread_(0)
{
}

ImportWorkerController::~ImportWorkerController()
{
    cancel();
}

void ImportWorkerController::start(const ImportDocument &document)
{
    if (thread_ != 0 && thread_->isRunning()) {
        return;
    }
    thread_ = new ImportRunnerThread(session_, document, this);
    connect(thread_, SIGNAL(completed(bool,QString)), this, SLOT(onCompleted(bool,QString)));
    connect(thread_, SIGNAL(progress(int,int,QString)), this, SLOT(onProgress(int,int,QString)));
    connect(thread_, SIGNAL(finished()), thread_, SLOT(deleteLater()));
    thread_->start();
}

void ImportWorkerController::cancel()
{
    if (session_ != 0) {
        session_->cancel();
    }
    if (thread_ != 0 && thread_->isRunning()) {
        thread_->wait(5000);
    }
    thread_ = 0;
}

bool ImportWorkerController::isRunning() const
{
    return thread_ != 0 && thread_->isRunning();
}

void ImportWorkerController::onCompleted(bool ok, const QString &message)
{
    emit finished(ok, message);
}

void ImportWorkerController::onProgress(int current, int total, const QString &message)
{
    emit progress(current, total, message);
}

} // namespace import
} // namespace arp
