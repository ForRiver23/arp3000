#include "scada_process.h"

#include "scada_config_source.h"

#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/scada/runtime.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QThread>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <string>
#include <vector>

namespace arp {
namespace scada {
namespace {

const int kStartupTimeoutMs = 30000;
const qint64 kReconnectIntervalMs = 1000;
// 遥测、遥信队列每批出队的条数。一批的回写在一次加锁里做完，持锁几十微秒，
// 不超过实时库抢锁时先重试的 50 微秒。
const int kPumpBatch = 256;

// 停止标志。信号处理函数只能写 sig_atomic_t，主循环看到后收尾退出。
volatile std::sig_atomic_t g_stopRequested = 0;

// HTLOCALID 的一行：COSID、SOEID、OVERLIMITID、OPERATIONID。
struct LocalIdRow {
    qint64 values[4];
    int rows;
};

int onLocalIdRow(void *user, int columns, const char *const *names, const char *const *values)
{
    (void)names;
    LocalIdRow *row = static_cast<LocalIdRow *>(user);
    if (columns < 4 || values == nullptr) {
        return 0;
    }
    for (int i = 0; i < 4; ++i) {
        row->values[i] = values[i] == nullptr ? 0 : QString::fromUtf8(values[i]).toLongLong();
    }
    row->rows += 1;
    return 0;
}

int onMaxLocalId(void *user, int columns, const char *const *names, const char *const *values)
{
    (void)names;
    qint64 *out = static_cast<qint64 *>(user);
    if (columns >= 1 && values != nullptr && values[0] != nullptr) {
        *out = QString::fromUtf8(values[0]).toLongLong();
    }
    return 0;
}

// 标准错误输出用的 UTF-8 字节串。
std::string utf8(const QString &text)
{
    return std::string(text.toUtf8().constData());
}

bool maxSequence(arp::db::Database *db, const char *table, qint64 *out, QString *error)
{
    const QString sql = QStringLiteral("SELECT MAX(LOCALID) FROM %1")
                            .arg(QString::fromLatin1(table));
    return db->query(sql, onMaxLocalId, out, error);
}

}  // namespace

void ScadaProcess::requestStop()
{
    g_stopRequested = 1;
}

ScadaProcess::ScadaProcess(const ScadaOptions &options)
    : m_options(options)
    , m_db()
    , m_runtime()
    , m_store()
    , m_seqCos(0)
    , m_seqSoe(0)
    , m_seqLimit(0)
    , m_seqOper(0)
    , m_seqSavedCos(0)
    , m_seqSavedSoe(0)
    , m_seqSavedLimit(0)
    , m_seqSavedOper(0)
    , m_lastRetryMs(0)
    , m_dbOk(true)
{
}

int ScadaProcess::run()
{
    QString error;
    if (!attachRealtime(&error)) {
        std::fprintf(stderr, "arp_scada: %s\n", utf8(error).c_str());
        return 2;
    }

    QElapsedTimer startClock;
    startClock.start();
    while (!connectDb(&error)) {
        if (startClock.elapsed() > kStartupTimeoutMs) {
            std::fprintf(stderr, "arp_scada: cannot connect database: %s\n",
                         utf8(error).c_str());
            rtdb::RtdbMng::instance().close();
            return 3;
        }
        QThread::msleep(200);
    }

    if (!ScadaConfigSource::load(&m_db, &m_runtime, &error)) {
        std::fprintf(stderr, "arp_scada: cannot load configuration: %s\n",
                     utf8(error).c_str());
        return 4;
    }
    if (!seedSequences(&error)) {
        std::fprintf(stderr, "arp_scada: cannot read HTLOCALID: %s\n", utf8(error).c_str());
        return 5;
    }
    if (!loadSpool(&error)) {
        std::fprintf(stderr, "arp_scada: cannot replay spool: %s\n", utf8(error).c_str());
        return 6;
    }

    std::printf("arp_scada instance=%s\nARP_READY\n", m_options.instance.toUtf8().constData());
    std::fflush(stdout);

    QElapsedTimer runClock;
    runClock.start();
    while (g_stopRequested == 0) {
        if (m_options.runForMs > 0 && runClock.elapsed() >= m_options.runForMs) {
            break;
        }
        tick();
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }

    flushEvents();
    rtdb::RtdbMng::instance().close();
    m_db.close();
    std::printf("arp_scada released pending=%d\n", m_store.pending());
    std::fflush(stdout);
    return 0;
}

bool ScadaProcess::attachRealtime(QString *error)
{
    const std::string name = m_options.instance.toStdString();
    QElapsedTimer clock;
    clock.start();
    for (;;) {
        const rtdb::WriteStatus status = rtdb::RtdbMng::instance().attachShared(name);
        if (status == rtdb::kOk) {
            return true;
        }
        if (clock.elapsed() > kStartupTimeoutMs) {
            *error = QStringLiteral("cannot attach realtime segment, status=%1")
                         .arg(static_cast<int>(status));
            return false;
        }
        QThread::msleep(100);
    }
}

bool ScadaProcess::connectDb(QString *error)
{
    m_db.close();
    if (!m_db.loadFromIni(m_options.dbConfigPath, error)) {
        return false;
    }
    return m_db.open(error);
}

bool ScadaProcess::seedSequences(QString *error)
{
    LocalIdRow seed;
    seed.rows = 0;
    for (int i = 0; i < 4; ++i) {
        seed.values[i] = 0;
    }
    if (!m_db.query(QStringLiteral("SELECT COSID, SOEID, OVERLIMITID, OPERATIONID FROM HTLOCALID"),
                    onLocalIdRow, &seed, error)) {
        return false;
    }
    if (seed.rows == 0
        && !m_db.exec(QStringLiteral(
               "INSERT INTO HTLOCALID (FAULTCURVEID, VQCID, COSID, SOEID, OVERLIMITID, "
               "OPERATIONID) VALUES (0, 0, 0, 0, 0, 0)"),
               error)) {
        return false;
    }
    // HTLOCALID 可能落后于事件表（上次写库失败后进程退出），两边取大的。
    qint64 maxCos = 0;
    qint64 maxSoe = 0;
    qint64 maxLimit = 0;
    qint64 maxOper = 0;
    if (!maxSequence(&m_db, "HTCOSLOG", &maxCos, error)
        || !maxSequence(&m_db, "HTSOELOG", &maxSoe, error)
        || !maxSequence(&m_db, "HTBREAKLIMITLOG", &maxLimit, error)
        || !maxSequence(&m_db, "HTOPERATIONLOG", &maxOper, error)) {
        return false;
    }
    m_seqCos = std::max(seed.values[0], maxCos);
    m_seqSoe = std::max(seed.values[1], maxSoe);
    m_seqLimit = std::max(seed.values[2], maxLimit);
    m_seqOper = std::max(seed.values[3], maxOper);
    // 保存值记为库里现在的值，序号推进了才会写回 HTLOCALID。
    m_seqSavedCos = seed.values[0];
    m_seqSavedSoe = seed.values[1];
    m_seqSavedLimit = seed.values[2];
    m_seqSavedOper = seed.values[3];
    m_runtime.setSequences(m_seqCos, m_seqSoe, m_seqLimit, m_seqOper);
    return true;
}

void ScadaProcess::tick()
{
    pumpDigital();
    pumpAnalog();
    pumpPower();
    pumpAcks();
    pumpCommands();
    pumpResults();
    recordEvents(m_runtime.poll());
    flushEvents();
}

void ScadaProcess::pumpDigital()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    // 成批出队、成批回写：一批只加两次锁，不是每条两次。
    std::vector<rtdb::DigitalValue> values;
    std::vector<rtdb::DigitalValue> images;
    for (;;) {
        values.clear();
        if (realtime.popYxBatch(&values, kPumpBatch) == 0) {
            break;
        }
        images.clear();
        for (const rtdb::DigitalValue &value : values) {
            DigitalSample sample;
            sample.hasValue = true;
            sample.REALVALUE = static_cast<qint64>(value.REALVALUE);
            sample.hasStatus = true;
            sample.STATUS = value.STATUS;
            sample.timeMs = value.CURRENTTIMETAG;
            sample.soe = false;
            const DigitalUpdateResult result = m_runtime.applyDigital(value.YXSIGNALID, sample);
            if (!result.found) {
                continue;
            }
            // 断面只回写运行库算出的品质和值，不进队列，避免 scada 再消费自己写的数据。
            // 变位后置未确认标志，记下这条变位的 LOCALID，确认时据此标记 HTCOSLOG 行。
            for (const HtCosLog &row : result.cos) {
                m_unacked.insert(value.YXSIGNALID, row.LOCALID);
            }
            rtdb::DigitalValue image;
            image.YXSIGNALID = value.YXSIGNALID;
            image.REALVALUE = static_cast<double>(result.row.REALVALUE);
            image.STATUS = result.row.STATUS;
            image.CURRENTTIMETAG = value.CURRENTTIMETAG;
            image.unacked = m_unacked.contains(value.YXSIGNALID) ? 1 : 0;
            images.push_back(image);
            ScadaEvents events;
            events.cos = result.cos;
            events.soe = result.soe;
            recordEvents(events);
        }
        realtime.updateYxImages(images);
    }

    rtdb::SoeValue soe;
    while (realtime.popSoe(&soe)) {
        DigitalSample sample;
        sample.hasValue = true;
        sample.REALVALUE = static_cast<qint64>(soe.REALVALUE);
        sample.hasStatus = true;
        sample.STATUS = soe.STATUS;
        sample.timeMs = soe.CURRENTTIMETAG;
        sample.soe = true;
        const DigitalUpdateResult result = m_runtime.applyDigital(soe.YXSIGNALID, sample);
        ScadaEvents events;
        events.cos = result.cos;
        events.soe = result.soe;
        recordEvents(events);
    }
}

void ScadaProcess::pumpAnalog()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::vector<rtdb::AnalogValue> values;
    std::vector<rtdb::AnalogValue> images;
    for (;;) {
        values.clear();
        if (realtime.popYcBatch(&values, kPumpBatch) == 0) {
            break;
        }
        images.clear();
        for (const rtdb::AnalogValue &value : values) {
            AnalogSample sample;
            sample.hasValue = true;
            sample.REALVALUE = value.REALVALUE;
            sample.hasStatus = true;
            sample.STATUS = value.STATUS;
            sample.timeMs = value.CURRENTTIMETAG;
            const AnalogUpdateResult result = m_runtime.applyAnalog(value.YCSIGNALID, sample);
            if (!result.found) {
                continue;
            }
            rtdb::AnalogValue image;
            image.YCSIGNALID = value.YCSIGNALID;
            image.REALVALUE = result.row.REALVALUE;
            image.STATUS = result.row.STATUS;
            image.CURRENTTIMETAG = value.CURRENTTIMETAG;
            // 越限状态由运行库按死区维护在 row.BREAKLIMIT 上，断面照此回写。
            image.BREAKLIMIT = result.row.BREAKLIMIT;
            images.push_back(image);
            if (!result.limits.isEmpty()) {
                ScadaEvents events;
                events.limits = result.limits;
                recordEvents(events);
            }
        }
        realtime.updateYcImages(images);
    }
}

void ScadaProcess::pumpPower()
{
    // 遥脉（RTPOWER 累计量）还没有运行库规则：越限、变位都不适用，断面已经由前置的 writeYm 写好，
    // 历史存储按断面采样（SIGTYPE 3）。这里取空遥脉队列，免得队列满后前置写不进断面。
    // 以后要做电度越限、换表或倒走告警时在这里接运行库。
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::vector<rtdb::PowerValue> values;
    for (;;) {
        values.clear();
        if (realtime.popYmBatch(&values, kPumpBatch) == 0) {
            break;
        }
    }
}

void ScadaProcess::pumpAcks()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    rtdb::AckValue ack;
    while (realtime.popAck(&ack)) {
        const qint64 yxId = ack.YXSIGNALID;
        const char *end = std::find(ack.ackPerson, ack.ackPerson + sizeof(ack.ackPerson), '\0');
        const QString person = QString::fromUtf8(ack.ackPerson,
                                                 static_cast<int>(end - ack.ackPerson));
        const auto it = m_unacked.find(yxId);
        if (it != m_unacked.end()) {
            m_store.addAck(it.value(), person);
            m_unacked.erase(it);
        }
        // 清未确认标志，断面上的值与品质保持不变。
        rtdb::DigitalValue current;
        if (realtime.readYx(yxId, &current)) {
            current.unacked = 0;
            realtime.updateYxImage(current);
        }
    }
}

void ScadaProcess::pumpCommands()
{
    rtdb::CommandValue command;
    while (rtdb::RtdbMng::instance().popCommand(&command)) {
        handleCommand(command);
    }
}

void ScadaProcess::pumpResults()
{
    rtdb::ControlResult result;
    while (rtdb::RtdbMng::instance().popControlResult(&result)) {
        handleResult(result);
    }
}

void ScadaProcess::handleCommand(const rtdb::CommandValue &command)
{
    // 操作员身份和条件由人机在下发请求时已经核对，这里按已核对处理，状态机只判阶段。
    ControlCommand control;
    control.CTRLSIGNALID = command.CTRLSIGNALID;
    control.CONTROLTYPE = command.CONTROLTYPE;
    control.OPERTYPE = command.OPERTYPE;
    control.hasOperValue = true;
    control.OPERVALUE = command.SETTINGVALUE;
    control.wfAvailable = true;
    control.wfCheckPassed = true;
    control.conditionPassed = true;
    control.operatorChecked = true;
    control.supervisorChecked = true;

    HtOperationLog log;
    switch (static_cast<int>(command.controlStep)) {
    case control_phase::Selected:
        log = m_runtime.select(control);
        break;
    case control_phase::Executing:
        log = m_runtime.execute(control);
        break;
    case control_phase::Cancel:
        log = m_runtime.cancel(control);
        break;
    default:
        return;
    }
    if (log.ok) {
        // 通过状态机的阶段交给前置下发。队列满时这一条不下发，结果仍写 HTOPERATIONLOG。
        rtdb::CommandValue down = command;
        if (rtdb::RtdbMng::instance().writeControlDown(down) != rtdb::kOk) {
            std::fprintf(stderr, "arp_scada: control downlink queue is full\n");
        }
    }
    recordOperation(log);
}

void ScadaProcess::handleResult(const rtdb::ControlResult &result)
{
    const bool deviceOk = result.resultCode == control_result::Success;
    recordOperation(m_runtime.confirm(result.CTRLSIGNALID, deviceOk));
}

void ScadaProcess::recordEvents(const ScadaEvents &events)
{
    for (const HtCosLog &row : events.cos) {
        m_store.addCos(row);
        trackSequence(row.LOCALID, &m_seqCos);
    }
    for (const HtSoeLog &row : events.soe) {
        m_store.addSoe(row);
        trackSequence(row.LOCALID, &m_seqSoe);
    }
    for (const HtBreakLimitLog &row : events.limits) {
        m_store.addLimit(row);
        trackSequence(row.LOCALID, &m_seqLimit);
    }
    for (const HtOperationLog &row : events.controls) {
        recordOperation(row);
    }
}

void ScadaProcess::recordOperation(const HtOperationLog &log)
{
    // 运行库给每条操作记录分配了 LOCALID；没有分配的（无效调用）不入库。
    if (log.LOCALID <= 0) {
        return;
    }
    m_store.addOperation(log);
    trackSequence(log.LOCALID, &m_seqOper);
}

void ScadaProcess::trackSequence(qint64 localId, qint64 *current)
{
    if (localId > *current) {
        *current = localId;
    }
}

bool ScadaProcess::loadSpool(QString *error)
{
    if (m_options.spoolPath.isEmpty() || !QFile::exists(m_options.spoolPath)) {
        return true;
    }
    QFile file(m_options.spoolPath);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot open %1").arg(m_options.spoolPath);
        return false;
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    file.close();
    if (!document.isObject()) {
        *error = QStringLiteral("spool file is not a JSON object");
        return false;
    }
    const QJsonObject root = document.object();
    QList<ScadaEventStore::Statement> statements;
    if (!ScadaEventStore::fromJson(root[QStringLiteral("statements")].toArray(), &statements)) {
        *error = QStringLiteral("spool file holds a malformed statement");
        return false;
    }
    // 落地文件里记的序号可能比库里的新：没写进库的那部分序号也要留着，不能重排。
    const QJsonObject sequences = root[QStringLiteral("sequences")].toObject();
    m_seqCos = std::max(m_seqCos, sequences[QStringLiteral("cos")].toString().toLongLong());
    m_seqSoe = std::max(m_seqSoe, sequences[QStringLiteral("soe")].toString().toLongLong());
    m_seqLimit = std::max(m_seqLimit, sequences[QStringLiteral("limit")].toString().toLongLong());
    m_seqOper = std::max(m_seqOper, sequences[QStringLiteral("oper")].toString().toLongLong());
    m_store.prepend(statements);
    m_runtime.setSequences(m_seqCos, m_seqSoe, m_seqLimit, m_seqOper);
    return true;
}

void ScadaProcess::writeSpool()
{
    if (m_options.spoolPath.isEmpty() || m_store.pending() == 0) {
        return;
    }
    QJsonObject sequences;
    sequences[QStringLiteral("cos")] = QString::number(m_seqCos);
    sequences[QStringLiteral("soe")] = QString::number(m_seqSoe);
    sequences[QStringLiteral("limit")] = QString::number(m_seqLimit);
    sequences[QStringLiteral("oper")] = QString::number(m_seqOper);
    QJsonObject root;
    root[QStringLiteral("sequences")] = sequences;
    root[QStringLiteral("statements")] = m_store.toJson();
    // QSaveFile 先写临时文件再换名，进程在写的途中被杀，旧文件仍完整。
    QSaveFile file(m_options.spoolPath);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void ScadaProcess::removeSpool()
{
    if (!m_options.spoolPath.isEmpty() && QFile::exists(m_options.spoolPath)) {
        QFile::remove(m_options.spoolPath);
    }
}

void ScadaProcess::flushEvents()
{
    if (m_seqCos != m_seqSavedCos || m_seqSoe != m_seqSavedSoe
        || m_seqLimit != m_seqSavedLimit || m_seqOper != m_seqSavedOper) {
        m_store.addSequences(m_seqCos, m_seqSoe, m_seqLimit, m_seqOper);
        m_seqSavedCos = m_seqCos;
        m_seqSavedSoe = m_seqSoe;
        m_seqSavedLimit = m_seqLimit;
        m_seqSavedOper = m_seqOper;
    }
    if (m_store.pending() == 0) {
        removeSpool();
        return;
    }
    // 先落地再写库：写库途中进程被强制结束，事件仍在文件里，下次启动补写。
    writeSpool();
    QString error;
    if (m_store.flush(&m_db, &error)) {
        m_dbOk = true;
        if (m_store.pending() == 0) {
            removeSpool();
        } else {
            writeSpool();
        }
        return;
    }
    // 部分成功时已写入库的语句要从落地文件里去掉，否则补写会重复插入。
    writeSpool();
    if (m_dbOk) {
        std::fprintf(stderr, "arp_scada: database write failed, events kept in memory: %s\n",
                     utf8(error).c_str());
    }
    m_dbOk = false;
    // 库断开时每秒重连一次。重连成功后，缓冲里的事件从断点继续写，不丢。
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastRetryMs >= kReconnectIntervalMs) {
        m_lastRetryMs = now;
        QString reconnectError;
        connectDb(&reconnectError);
    }
}

}  // namespace scada
}  // namespace arp
