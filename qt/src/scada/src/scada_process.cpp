#include "scada_process.h"

#include "scada_config_source.h"

#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/scada/runtime.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QThread>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <string>

namespace arp {
namespace scada {
namespace {

const int kStartupTimeoutMs = 30000;
const qint64 kReconnectIntervalMs = 1000;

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

bool maxSequence(ArpDb *db, const char *table, qint64 *out, QString *error)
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
    pumpCommands();
    pumpResults();
    recordEvents(m_runtime.poll());
    flushEvents();
}

void ScadaProcess::pumpDigital()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    rtdb::DigitalValue value;
    while (realtime.popYx(&value)) {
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
        rtdb::DigitalValue image;
        image.YXSIGNALID = value.YXSIGNALID;
        image.REALVALUE = static_cast<double>(result.row.REALVALUE);
        image.STATUS = result.row.STATUS;
        image.CURRENTTIMETAG = value.CURRENTTIMETAG;
        realtime.updateYxImage(image);
        ScadaEvents events;
        events.cos = result.cos;
        events.soe = result.soe;
        recordEvents(events);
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
    rtdb::AnalogValue value;
    while (realtime.popYc(&value)) {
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
        realtime.updateYcImage(image);
        ScadaEvents events;
        events.limits = result.limits;
        recordEvents(events);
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
        return;
    }
    QString error;
    if (m_store.flush(&m_db, &error)) {
        m_dbOk = true;
        return;
    }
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
