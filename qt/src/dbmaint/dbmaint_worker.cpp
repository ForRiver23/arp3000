#include "dbmaint_worker.h"

#include "dbmaint_text.h"

#include <QDate>
#include <QMetaType>

namespace arp {
namespace dbmaint {

namespace {

class WorkerProgress : public ProgressSink {
public:
    explicit WorkerProgress(TaskWorker *worker, QAtomicInt *cancel)
        : m_worker(worker)
        , m_cancel(cancel) {
    }

    void report(int done, int total, const QString &text)
    {
        if (m_worker != 0) {
            emit m_worker->taskProgress(done, total, text);
        }
    }

    bool cancelled() const
    {
        return m_cancel != 0 && m_cancel->loadAcquire() != 0;
    }

private:
    TaskWorker *m_worker;
    QAtomicInt *m_cancel;
};

} // namespace

TaskWorker::TaskWorker(QAtomicInt *cancel, QObject *parent)
    : QObject(parent)
    , m_cancel(cancel)
    , m_injected(0)
    , m_library(0)
    , m_hooks(0)
    , m_useLibrary(false)
    , m_busy(false)
    , m_planValid(false) {
    qRegisterMetaType<QVector<QStringList> >("QVector<QStringList>");
}

TaskWorker::~TaskWorker()
{
    delete m_library;
    m_library = 0;
}

void TaskWorker::setSession(Session *session)
{
    m_injected = session;
}

void TaskWorker::setHooks(MaintenanceHooks *hooks)
{
    m_hooks = hooks;
}

Session *TaskWorker::active() const
{
    if (m_useLibrary && m_library != 0 && m_library->isOpen()) {
        return m_library;
    }
    return m_injected;
}

bool TaskWorker::begin(const QString &token)
{
    if (m_busy) {
        emit taskFailed(token, trLine("正在执行其他任务"));
        return false;
    }
    m_busy = true;
    if (m_cancel != 0) {
        m_cancel->storeRelease(0);
    }
    return true;
}

void TaskWorker::finish()
{
    m_busy = false;
}

QVector<QStringList> TaskWorker::gridRows(const SqlResult &result) const
{
    QVector<QStringList> rows;
    for (int r = 0; r < result.rows.size(); ++r) {
        QStringList line;
        for (int c = 0; c < result.rows.at(r).size(); ++c) {
            const SqlValue value = result.rows.at(r).at(c);
            line.append(value.isNull ? QString() : value.text);
        }
        rows.append(line);
    }
    return rows;
}

void TaskWorker::previewImport(QString table, QString path)
{
    const QString token = QString::fromLatin1(taskid::kImportPreview);
    if (!begin(token)) {
        return;
    }
    SqlResult preview;
    int total = 0;
    QString error;
    if (!previewImportFile(table, path, &preview, &total, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    emit tableReady(token, preview.columns, gridRows(preview), total);
    finish();
    emit taskMessage(token, true, trLine("已生成导入预览"));
}

void TaskWorker::commitImport(QString table, QString path)
{
    const QString token = QString::fromLatin1(taskid::kImportCommit);
    if (!begin(token)) {
        return;
    }
    WorkerProgress progress(this, m_cancel);
    QString summary;
    QString error;
    const bool ok = runImport(active(), m_hooks, table, path, &progress, &summary, &error);
    finish();
    if (!ok) {
        emit taskFailed(token, error);
        return;
    }
    emit taskMessage(token, true, summary);
}

void TaskWorker::previewExport(QString table)
{
    const QString token = QString::fromLatin1(taskid::kExportPreview);
    if (!begin(token)) {
        return;
    }
    SqlResult preview;
    int total = 0;
    QString error;
    if (!arp::dbmaint::previewExport(active(), table, &preview, &total, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    emit tableReady(token, preview.columns, gridRows(preview), total);
    finish();
    emit taskMessage(token, true, trLine("已生成导出预览"));
}

void TaskWorker::commitExport(QString table, QString path)
{
    const QString token = QString::fromLatin1(taskid::kExportCommit);
    if (!begin(token)) {
        return;
    }
    WorkerProgress progress(this, m_cancel);
    QString summary;
    QString error;
    const bool ok = runExport(active(), m_hooks, table, path, &progress, &summary, &error);
    finish();
    if (!ok) {
        emit taskFailed(token, error);
        return;
    }
    emit taskMessage(token, true, summary);
}

void TaskWorker::reloadUpgrade()
{
    const QString token = QString::fromLatin1(taskid::kUpgradeLoad);
    if (!begin(token)) {
        return;
    }
    UpgradeView view;
    QString error;
    if (!arp::dbmaint::loadUpgrade(active(), &view, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    QStringList fields;
    fields << (view.hasSys ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    fields << view.sysId << view.cfgVersion << view.updateTime << view.version << view.years;
    fields << (view.hasDb ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    fields << view.dbId << view.modifyFlag << view.dbVersion << view.modifyResult;
    finish();
    emit upgradeReady(fields);
    emit taskMessage(token, true, trLine("已读取版本"));
}

void TaskWorker::writeCfg(QString id, QString version, QString timeText)
{
    const QString token = QString::fromLatin1(taskid::kUpgradeCfg);
    if (!begin(token)) {
        return;
    }
    QString error;
    if (!writeCfgVersion(active(), id, version, timeText, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    UpgradeView view;
    if (!arp::dbmaint::loadUpgrade(active(), &view, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    QStringList fields;
    fields << (view.hasSys ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    fields << view.sysId << view.cfgVersion << view.updateTime << view.version << view.years;
    fields << (view.hasDb ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    fields << view.dbId << view.modifyFlag << view.dbVersion << view.modifyResult;
    finish();
    emit upgradeReady(fields);
    emit taskMessage(token, true, trLine("已写回配置版本和更新时间"));
}

void TaskWorker::writeDb(QString id, QString flag, QString timeText, QString result)
{
    const QString token = QString::fromLatin1(taskid::kUpgradeDb);
    if (!begin(token)) {
        return;
    }
    QString error;
    if (!writeDbVersion(active(), id, flag, timeText, result, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    UpgradeView view;
    if (!arp::dbmaint::loadUpgrade(active(), &view, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    QStringList fields;
    fields << (view.hasSys ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    fields << view.sysId << view.cfgVersion << view.updateTime << view.version << view.years;
    fields << (view.hasDb ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    fields << view.dbId << view.modifyFlag << view.dbVersion << view.modifyResult;
    finish();
    emit upgradeReady(fields);
    emit taskMessage(token, true, trLine("已写回改库版本"));
}

void TaskWorker::previewCleanup()
{
    const QString token = QString::fromLatin1(taskid::kCleanupPreview);
    if (!begin(token)) {
        return;
    }
    CleanupPlan plan;
    QString error;
    if (!arp::dbmaint::previewCleanup(active(), QDate::currentDate(), &plan, &error)) {
        m_planValid = false;
        finish();
        emit taskFailed(token, error);
        return;
    }
    m_plan = plan;
    m_planValid = true;
    QStringList titles;
    QStringList tables;
    QStringList notes;
    QStringList totals;
    QStringList deletes;
    QStringList selectable;
    for (int i = 0; i < plan.items.size(); ++i) {
        titles << plan.items.at(i).title;
        tables << plan.items.at(i).table;
        notes << plan.items.at(i).note;
        totals << QString::number(plan.items.at(i).totalCount);
        deletes << QString::number(plan.items.at(i).deleteCount);
        selectable << (plan.items.at(i).selectable ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    }
    finish();
    emit cleanupReady(plan.yearsText,
                      plan.cutoff,
                      plan.blockReason,
                      plan.canDelete ? QString::fromLatin1("1") : QString::fromLatin1("0"),
                      titles,
                      tables,
                      notes,
                      totals,
                      deletes,
                      selectable);
    emit taskMessage(token, true, plan.canDelete ? trLine("已生成清理预览") : plan.blockReason);
}

void TaskWorker::commitCleanup(QStringList tables)
{
    const QString token = QString::fromLatin1(taskid::kCleanupCommit);
    if (!begin(token)) {
        return;
    }
    if (!m_planValid) {
        finish();
        emit taskFailed(token, trLine("请先预览"));
        return;
    }
    WorkerProgress progress(this, m_cancel);
    QString summary;
    QString error;
    const bool ok = runCleanup(active(), m_plan, tables, &progress, &summary, &error);
    m_planValid = false;
    finish();
    if (!ok) {
        emit taskFailed(token, error);
        return;
    }
    emit taskMessage(token, true, summary);
}

void TaskWorker::writeRetention(QString id, QString years)
{
    const QString token = QString::fromLatin1(taskid::kRetention);
    if (!begin(token)) {
        return;
    }
    QString error;
    if (!arp::dbmaint::writeRetention(active(), id, years, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    m_planValid = false;
    finish();
    emit taskMessage(token, true, trLine("已写回历史数据保存年数"));
}

void TaskWorker::loadHistory(QString table)
{
    const QString token = QString::fromLatin1(taskid::kHistory);
    if (!begin(token)) {
        return;
    }
    SqlResult result;
    int total = 0;
    QString error;
    if (!arp::dbmaint::loadHistory(active(), table, &result, &total, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    emit tableReady(token, result.columns, gridRows(result), total);
    finish();
    emit taskMessage(token, true, trLine("已读取历史记录"));
}

void TaskWorker::loadBackup()
{
    const QString token = QString::fromLatin1(taskid::kBackupLoad);
    if (!begin(token)) {
        return;
    }
    SqlResult result;
    int total = 0;
    QString error;
    if (!loadBackupJobs(active(), &result, &total, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    emit tableReady(token, result.columns, gridRows(result), total);
    finish();
    emit taskMessage(token, true, trLine("已读取数据泵作业"));
}

void TaskWorker::commitBackup(QString note)
{
    const QString token = QString::fromLatin1(taskid::kBackup);
    if (!begin(token)) {
        return;
    }
    if (m_hooks == 0) {
        finish();
        emit taskFailed(token, trLine("没有备份回调"));
        return;
    }
    WorkerProgress progress(this, m_cancel);
    QString summary;
    QString error;
    const bool ok = m_hooks->backup(active(), note, &progress, &summary, &error);
    finish();
    if (!ok) {
        emit taskFailed(token, error);
        return;
    }
    emit taskMessage(token, true, summary);
}

void TaskWorker::commitRestore(QString note)
{
    const QString token = QString::fromLatin1(taskid::kRestore);
    if (!begin(token)) {
        return;
    }
    if (m_hooks == 0) {
        finish();
        emit taskFailed(token, trLine("没有恢复回调"));
        return;
    }
    WorkerProgress progress(this, m_cancel);
    QString summary;
    QString error;
    const bool ok = m_hooks->restore(active(), note, &progress, &summary, &error);
    finish();
    if (!ok) {
        emit taskFailed(token, error);
        return;
    }
    emit taskMessage(token, true, summary);
}

void TaskWorker::openLibrary(QString iniPath)
{
    const QString token = QString::fromLatin1(taskid::kOpenLibrary);
    if (!begin(token)) {
        return;
    }
    LibrarySession *library = new LibrarySession();
    QString error;
    if (!library->loadIni(iniPath, &error) || !library->open(&error)) {
        delete library;
        finish();
        emit taskFailed(token, error);
        return;
    }
    delete m_library;
    m_library = library;
    m_useLibrary = true;
    m_planValid = false;
    QString message = trLine("驱动会话已打开");
    if (library->host().trimmed().isEmpty()) {
        message = trLine("驱动会话已打开，主机未填写");
    } else {
        message = trLine("驱动会话已打开，主机：") + library->host();
    }
    finish();
    emit taskMessage(token, true, message);
}

void TaskWorker::useMemory()
{
    const QString token = QString::fromLatin1(taskid::kUseMemory);
    if (!begin(token)) {
        return;
    }
    m_useLibrary = false;
    if (m_library != 0) {
        m_library->close();
    }
    m_planValid = false;
    finish();
    emit taskMessage(token, true, trLine("已改用内存会话"));
}

} // namespace dbmaint
} // namespace arp
