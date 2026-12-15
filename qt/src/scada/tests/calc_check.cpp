// arp_scada_calc_check：实时计算进程 arp_rtcalc 的端到端自检。返回 0 表示全部通过。
//
// 临时 SQLite 库由 01_schema.sql 与合成夹具建成，本程序只在这个临时库里加函数表、计算量和计算点
// （全部是合成数据）。起 arp_rtdbmng、arp_scada、arp_rtcalc 三个子进程，实例名带进程号和随机后缀。
// 本进程扮演前置：往实时库写遥测，读计算点的断面核对。
//   0. 装载：一个函数、五个计算量登记，写不对的计算量、指向没有计算量的点都跳过并报告。
//   1. 计算点按表达式更新：遥测、遥信、遥脉三种目标；calc(号) 引用编号更大的计算量，
//      重排后同一轮算出（两个计算点的时标相同）；除数为零的计算量写成品质无效。
//   2. 计算出的遥信由 arp_scada 照常判变位，HTCOSLOG 有这一行。
//   3. 输入品质无效：结果缺数，计算点品质无效。
//   4. 段头节点角色为备时不算不写，回到单机后接着算。
//   5. 量前置写入到计算点更新的时延（计算周期 100 毫秒）。
//   6. 表达式写法选 ns3000（转换规则还没有）：每一行都报告并跳过，进程照常就绪、退出。
// --extra n 再加 n 个计算点（每个 ADD(MUL(yc(1), k), yc(2))），量一轮的耗时；ctest 用缺省 0。
// 总时限 90 秒。

#include "arp/core/process_stop.h"
#include "arp/core/service_launch.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/quality.h"

#include "arp/db/database.h"

#include <QByteArray>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QList>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace {

using arp::rtdb::AnalogValue;
using arp::rtdb::DigitalValue;
using arp::rtdb::PowerValue;
using arp::rtdb::RtdbMng;

const char kProgramName[] = "arp_scada_calc_check";
const char kProgramVersion[] = "2.01beta";
const int kBudgetMs = 90000;
const int kStartTimeoutMs = 20000;
const int kWaitMs = 10000;
const int kPeriodMs = 100;
const qint64 kExtraBase = 1000;
const int kLatencyRounds = 20;

// 计算点与计算量（只在临时库里加）。
const qint64 kSumPoint = 3;      // CALCID 10：yc(1) + yc(2)
const qint64 kTwicePoint = 4;    // CALCID 5：TWICE(calc(10))，引用编号更大的计算量
const qint64 kErrorPoint = 5;    // CALCID 40：除数为零
const qint64 kOrphanPoint = 6;   // CALCID 99：没有这个计算量
const qint64 kFlagPoint = 2;     // 遥信，CALCID 20：GT(calc(10), 100)
const qint64 kPowerPoint = 1;    // 遥脉，CALCID 30：MUL(yc(1), 10)

int g_failed = 0;
QElapsedTimer g_clock;

void expectTrue(bool cond, const std::string &name)
{
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name.c_str());
        g_failed += 1;
    }
}

bool waitUntil(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (!predicate()) {
        if (clock.elapsed() > timeoutMs) {
            return false;
        }
        QThread::msleep(2);
    }
    return true;
}

bool waitForToken(QProcess *child, const QByteArray &token, QByteArray *output, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (!output->contains(token)) {
        if (clock.elapsed() > timeoutMs) {
            return false;
        }
        child->waitForReadyRead(50);
        *output += child->readAllStandardOutput();
        if (child->state() == QProcess::NotRunning) {
            *output += child->readAllStandardOutput();
            return output->contains(token);
        }
    }
    return true;
}

// 先请子进程正常退出（Linux 上宿主据此释放共享段；Windows 上发 CTRL_BREAK，见 arp/core/process_stop.h），
// 发不出去或超时再强制结束。返回退出码，没正常退出时为 -1。
int stopChild(QProcess *child, QByteArray *output)
{
    if (child->state() != QProcess::NotRunning) {
        if (!arp::core::requestGracefulStop(child) || !child->waitForFinished(5000)) {
            child->kill();
            child->waitForFinished(5000);
        }
    }
    if (output != nullptr) {
        *output += child->readAll();
    }
    return child->exitStatus() == QProcess::NormalExit ? child->exitCode() : -1;
}

void writeIni(const QString &path, const QString &driverPath, const QString &dbPath)
{
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QByteArray text;
        text += "driver=sqlite\n";
        text += "library=" + driverPath.toUtf8() + "\n";
        text += "host=\nport=0\n";
        text += "database=" + dbPath.toUtf8() + "\n";
        text += "user=\n";
        file.write(text);
    }
}

// 合成的遥测点（列与夹具相同），CALCID 指向计算量。
QString analogRow(qint64 id, qint64 calcId)
{
    return QStringLiteral(
               "INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, PROPERTY, "
               "SIGNALGRADE, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, ALARMAVAILBLE, "
               "ALARMTOP, ALARMTOPDEATH, ALARMBOTTOM, ALARMBOTTOMDEATH, ALARMGRADE, ALARMHITOP, "
               "ALARMHITOPDEATH, ALARMLOWBOTTOM, ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, PTORCT, "
               "TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, CALCID, STOREMODE, LINKCTRLID, SCALE, "
               "SCOPE, YCMAXVALUE) VALUES (%1, 'calc point %1', 1, 1, 0, 0, 0, 1, 1, 1, %1, 0, 0, "
               "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, %2, 0, 0, 1, 0, 0)")
        .arg(id)
        .arg(calcId);
}

QString calculationRow(qint64 calcId, const QString &expression)
{
    return QStringLiteral("INSERT INTO RTCALCULATION (CALCID, EXPRESSION) VALUES (%1, '%2')")
        .arg(calcId)
        .arg(expression);
}

bool prepareDatabase(const QString &iniPath, const QString &schema, const QString &fixture,
                     int extra)
{
    arp::db::Database setup;
    QString error;
    if (!setup.loadFromIni(iniPath, &error) || !setup.open(&error)) {
        std::fprintf(stderr, "%s: cannot open temporary database: %s\n", kProgramName,
                     error.toUtf8().constData());
        return false;
    }
    int statements = 0;
    bool ok = setup.execScript(schema, &statements, &error)
              && setup.execScript(fixture, &statements, &error);
    QStringList sql;
    sql << QStringLiteral("INSERT INTO FUNCTABLE (FUNCID, NAME, EXPRESSION) VALUES "
                          "(1, 'TWICE', 'function(a) return MUL(a, 2) end')")
        << calculationRow(5, QStringLiteral("TWICE(calc(10))"))
        << calculationRow(10, QStringLiteral("yc(1) + yc(2)"))
        << calculationRow(20, QStringLiteral("GT(calc(10), 100)"))
        << calculationRow(30, QStringLiteral("MUL(yc(1), 10)"))
        << calculationRow(40, QStringLiteral("DIV(yc(1), 0)"))
        << calculationRow(50, QStringLiteral("yc(1) +"))
        << QStringLiteral("UPDATE RTANALOG SET CALCID = 10 WHERE YCSIGNALID = %1").arg(kSumPoint)
        << analogRow(kTwicePoint, 5) << analogRow(kErrorPoint, 40) << analogRow(kOrphanPoint, 99)
        << QStringLiteral("UPDATE RTDIGITAL SET CALCID = 20 WHERE YXSIGNALID = %1").arg(kFlagPoint)
        << QStringLiteral("UPDATE RTPOWER SET CALCID = 30 WHERE YMSIGNALID = %1").arg(kPowerPoint);
    for (int k = 1; k <= extra; ++k) {
        sql << calculationRow(kExtraBase + k, QStringLiteral("ADD(MUL(yc(1), %1), yc(2))").arg(k))
            << analogRow(kExtraBase + k, kExtraBase + k);
    }
    ok = ok && setup.exec(QStringLiteral("BEGIN"), &error);
    for (int i = 0; ok && i < sql.size(); ++i) {
        ok = setup.exec(sql.at(i), &error);
    }
    ok = ok && setup.exec(QStringLiteral("COMMIT"), &error);
    if (!ok) {
        std::fprintf(stderr, "%s: cannot prepare the temporary database: %s\n", kProgramName,
                     error.toUtf8().constData());
    }
    setup.close();
    return ok;
}

bool writeAnalog(RtdbMng &front, qint64 id, double value, qint64 status)
{
    AnalogValue analog;
    analog.YCSIGNALID = id;
    analog.REALVALUE = value;
    analog.STATUS = status;
    analog.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    analog.BREAKLIMIT = 0;
    return front.writeYc(analog) == arp::rtdb::kOk;
}

bool analogIs(RtdbMng &front, qint64 id, double value, bool good, AnalogValue *out = nullptr)
{
    AnalogValue analog;
    if (!front.readYc(id, &analog)) {
        return false;
    }
    if (out != nullptr) {
        *out = analog;
    }
    const bool invalid = (analog.STATUS & arp::scada::quality::Invalid) != 0;
    return good ? (!invalid && analog.REALVALUE == value) : invalid;
}

bool digitalIs(RtdbMng &front, qint64 id, double value, bool good, DigitalValue *out = nullptr)
{
    DigitalValue digital;
    if (!front.readYx(id, &digital)) {
        return false;
    }
    if (out != nullptr) {
        *out = digital;
    }
    const bool invalid = (digital.STATUS & arp::scada::quality::Invalid) != 0;
    return good ? (!invalid && digital.REALVALUE == value) : invalid;
}

bool powerIs(RtdbMng &front, qint64 id, double value)
{
    PowerValue power;
    return front.readPower(id, &power) && power.REALVALUE == value
           && (power.STATUS & arp::scada::quality::Invalid) == 0;
}

qint64 cosRows(arp::db::Database *db, qint64 yxId, double newValue)
{
    QList<arp::DbRow> rows;
    QString error;
    QList<arp::DbParam> params;
    params << arp::DbParam::integerParam(yxId) << arp::DbParam::realParam(newValue);
    if (!db->queryRows(QStringLiteral("SELECT COUNT(*) FROM HTCOSLOG WHERE YXID = ? AND "
                                      "NEWVALUE = ?"),
                       params, &rows, &error)
        || rows.isEmpty()) {
        return -1;
    }
    return rows.first().first().text().toLongLong();
}

struct Paths {
    QString host;
    QString scada;
    QString rtcalc;
    QString driver;
    QString schema;
    QString fixture;
};

bool startChild(QProcess *child, const QString &program, const QStringList &args,
                QByteArray *output, const char *what)
{
    child->setProcessChannelMode(QProcess::MergedChannels);
    arp::core::prepareGracefulStop(child);
    QString launchProg;
    QStringList launchArgs;
    arp::core::resolveServiceLaunch(program, args, &launchProg, &launchArgs);
    child->start(launchProg, launchArgs);
    if (!child->waitForStarted(kStartTimeoutMs)
        || !waitForToken(child, "ARP_READY", output, kStartTimeoutMs)) {
        std::fprintf(stderr, "%s: %s did not become ready\n%s", kProgramName, what,
                     output->constData());
        return false;
    }
    return true;
}

// 第 0 项：装载报告。
void checkLoad(const QByteArray &output, int extra)
{
    const QByteArray expected = QStringLiteral("loaded functions=1 calculations=%1 targets=%2 "
                                               "skipped=2")
                                    .arg(5 + extra)
                                    .arg(5 + extra)
                                    .toUtf8();
    expectTrue(output.contains(expected), "load report: " + std::string(expected.constData()));
    expectTrue(output.contains("RTCALCULATION CALCID=50"), "bad expression reported");
    expectTrue(output.contains("RTANALOG YCSIGNALID=6"), "point without a calculation reported");
}

// 第 1、2 项：三种目标、依赖重排、错误、计算出的遥信经 scada 判变位。
void scenarioValues(RtdbMng &front, arp::db::Database *verifier)
{
    expectTrue(writeAnalog(front, 1, 10.0, 0) && writeAnalog(front, 2, 20.0, 0),
               "front writes the inputs");
    expectTrue(waitUntil(
                   [&front]() {
                       return analogIs(front, kSumPoint, 30.0, true)
                              && analogIs(front, kTwicePoint, 60.0, true)
                              && digitalIs(front, kFlagPoint, 0.0, true)
                              && powerIs(front, kPowerPoint, 100.0)
                              && analogIs(front, kErrorPoint, 0.0, false);
                   },
                   kWaitMs),
               "calculated points follow the inputs (sum, function on calc(), flag, power, "
               "division by zero invalid)");
    expectTrue(writeAnalog(front, 1, 100.0, 0), "front changes yc 1");
    expectTrue(waitUntil(
                   [&front]() {
                       return analogIs(front, kTwicePoint, 240.0, true)
                              && digitalIs(front, kFlagPoint, 1.0, true)
                              && powerIs(front, kPowerPoint, 1000.0);
                   },
                   kWaitMs),
               "calculated points follow the change");
    AnalogValue sum = AnalogValue();
    AnalogValue twice = AnalogValue();
    DigitalValue flag = DigitalValue();
    expectTrue(analogIs(front, kSumPoint, 120.0, true, &sum)
                   && analogIs(front, kTwicePoint, 240.0, true, &twice)
                   && digitalIs(front, kFlagPoint, 1.0, true, &flag),
               "calculated values after the change");
    expectTrue(sum.CURRENTTIMETAG == twice.CURRENTTIMETAG
                   && sum.CURRENTTIMETAG == flag.CURRENTTIMETAG,
               "calc(10) and the calculations that read it are computed in the same cycle");
    expectTrue(waitUntil([verifier]() { return cosRows(verifier, kFlagPoint, 1.0) >= 1; },
                         kWaitMs),
               "scada records the change of the calculated status point in HTCOSLOG");
}

// rtcalc 重启（以及由备升主）后的头一轮：引用编号更大的计算量（TWICE(calc(10))）的目标点不被写成
// 品质无效。按只读游标看重启后写进遥测队列的每一条。
void scenarioRestart(RtdbMng &front, QProcess *calc, const Paths &paths, const QString &instance,
                     const QString &iniPath)
{
    expectTrue(analogIs(front, kTwicePoint, 240.0, true), "restart: calculated point is good");
    arp::rtdb::QueueCursor cursor = front.cursorAtEnd(arp::rtdb::kQueueYc);
    stopChild(calc, nullptr);
    QByteArray output;
    expectTrue(startChild(calc, paths.rtcalc,
                          QStringList() << QStringLiteral("--instance") << instance
                                        << QStringLiteral("--db-config") << iniPath
                                        << QStringLiteral("--period-ms")
                                        << QString::number(kPeriodMs),
                          &output, "arp_rtcalc"),
               "restart: rtcalc restarted");
    QThread::msleep(5 * kPeriodMs);
    std::vector<AnalogValue> written;
    std::uint64_t lost = 0;
    front.readYcSince(&cursor, &written, 4096, &lost);
    int twiceWrites = 0;
    int twiceInvalid = 0;
    for (const AnalogValue &value : written) {
        if (value.YCSIGNALID == kTwicePoint) {
            twiceWrites += 1;
            if ((value.STATUS & arp::scada::quality::Invalid) != 0) {
                twiceInvalid += 1;
            }
        }
    }
    expectTrue(lost == 0, "restart: cursor kept up with the queue");
    expectTrue(twiceWrites >= 1, "restart: the first cycle rewrites the calculated point");
    expectTrue(twiceInvalid == 0,
               "restart: no invalid write for a calculation that reads a later one");
    expectTrue(analogIs(front, kTwicePoint, 240.0, true), "restart: calculated point stays good");
}

// 在线改了配置（改库）：计算量 30 的表达式从 MUL(yc(1), 10) 改成 MUL(yc(1), 20)，按统一入口的写法记一个
// 版本。宿主把新版本写进段头，rtcalc 运行中换上新的计算器：遥脉点跟着新表达式变，引用后面计算量的点
// 在换计算器前后都不被写成品质无效。
void scenarioReload(RtdbMng &front, arp::db::Database *verifier, QProcess *calc)
{
    expectTrue(powerIs(front, kPowerPoint, 1000.0), "reload: power point follows yc 1 x 10");
    arp::rtdb::QueueCursor cursor = front.cursorAtEnd(arp::rtdb::kQueueYc);
    QString error;
    const QStringList sql = QStringList()
        << QStringLiteral("UPDATE RTCALCULATION SET EXPRESSION = 'MUL(yc(1), 20)' WHERE CALCID = 30")
        << QStringLiteral("INSERT INTO CFGMODIFYINDEXLOG (ID, INDEXID, MODIFYTIME, SAVEHISTORY, "
                          "MODIFYUSER, SAVEUSER, INDEXTYPE) VALUES (1, 1, '2026-11-17 09:00:00', 1, "
                          "'check', 'check', 1)")
        << QStringLiteral("INSERT INTO RTMODIFYONLINE (ID, TABLETYPE, TABLENAME, RECORDID, "
                          "MODIFYTIME, UPDATEDBVERSION, MODIFYTYPE, DBTYPE) VALUES (1, 0, "
                          "'RTCALCULATION', 30, '2026-11-17 09:00:00', 1, 2, 0)");
    bool written = true;
    for (const QString &statement : sql) {
        written = written && verifier->exec(statement, &error);
    }
    expectTrue(written, "reload: calculation change committed with a version");
    QByteArray output;
    expectTrue(waitForToken(calc, "configuration reloaded", &output, kWaitMs),
               "reload: rtcalc reloaded the calculations");
    expectTrue(waitUntil([&front]() { return powerIs(front, kPowerPoint, 2000.0); }, kWaitMs),
               "reload: power point follows the new expression");
    QThread::msleep(3 * kPeriodMs);
    std::vector<AnalogValue> written2;
    std::uint64_t lost = 0;
    front.readYcSince(&cursor, &written2, 4096, &lost);
    int invalid = 0;
    for (const AnalogValue &value : written2) {
        if (value.YCSIGNALID == kTwicePoint && (value.STATUS & arp::scada::quality::Invalid) != 0) {
            invalid += 1;
        }
    }
    expectTrue(lost == 0 && invalid == 0,
               "reload: no invalid write for a calculation that reads a later one");
    expectTrue(analogIs(front, kTwicePoint, 240.0, true), "reload: other calculations unchanged");
}

// 第 3 项：输入品质无效。
void scenarioInvalidInput(RtdbMng &front)
{
    expectTrue(writeAnalog(front, 2, 20.0, arp::scada::quality::Invalid),
               "front marks yc 2 invalid");
    expectTrue(waitUntil(
                   [&front]() {
                       return analogIs(front, kSumPoint, 0.0, false)
                              && analogIs(front, kTwicePoint, 0.0, false)
                              && digitalIs(front, kFlagPoint, 0.0, false);
                   },
                   kWaitMs),
               "an invalid input makes the dependent calculated points invalid");
}

// 第 4 项：备机不算。
void scenarioStandby(RtdbMng &front)
{
    expectTrue(front.setNodeRole(arp::rtdb::NodeRoleStandby) == arp::rtdb::kOk,
               "segment role set to standby");
    QThread::msleep(3 * kPeriodMs);
    expectTrue(writeAnalog(front, 2, 30.0, 0), "front writes yc 2 while standby");
    QThread::msleep(5 * kPeriodMs);
    expectTrue(analogIs(front, kSumPoint, 0.0, false), "standby does not calculate");
    expectTrue(front.setNodeRole(arp::rtdb::NodeRoleUnknown) == arp::rtdb::kOk,
               "segment role back to single node");
    expectTrue(waitUntil([&front]() { return analogIs(front, kSumPoint, 130.0, true); }, kWaitMs),
               "calculation resumes after the standby role is gone");
}

// 第 5 项：时延。每次改 yc 1，等计算点 4（两级计算）更新。
void scenarioLatency(RtdbMng &front, int extra)
{
    std::vector<qint64> latencies;
    for (int round = 0; round < kLatencyRounds; ++round) {
        const double input = 200.0 + round;
        const double expected = 2.0 * (input + 30.0);
        // 写入时刻相对计算周期随机，不然每次都紧跟在上一轮之后，量到的总是一个整周期。
        QThread::msleep(static_cast<unsigned long>(QRandomGenerator::global()->bounded(kPeriodMs)));
        QElapsedTimer clock;
        clock.start();
        expectTrue(writeAnalog(front, 1, input, 0), "front writes yc 1 for latency");
        const bool updated = waitUntil(
            [&front, expected]() { return analogIs(front, kTwicePoint, expected, true); },
            kWaitMs);
        expectTrue(updated, "calculated point updated in the latency round");
        latencies.push_back(clock.elapsed());
    }
    std::sort(latencies.begin(), latencies.end());
    std::printf("%s: front write to calculated point (period %d ms) n=%zu p50=%lldms max=%lldms\n",
                kProgramName, kPeriodMs, latencies.size(),
                static_cast<long long>(latencies[latencies.size() / 2]),
                static_cast<long long>(latencies.back()));
    if (extra > 0) {
        // 全部附加计算点都跟上最后一次改动。
        const double input = 200.0 + kLatencyRounds - 1;
        QElapsedTimer clock;
        clock.start();
        const bool all = waitUntil(
            [&front, extra, input]() {
                for (int k = 1; k <= extra; k += std::max(1, extra / 100)) {
                    if (!analogIs(front, kExtraBase + k, input * k + 30.0, true)) {
                        return false;
                    }
                }
                return analogIs(front, kExtraBase + extra, input * extra + 30.0, true);
            },
            kWaitMs * 3);
        expectTrue(all, "extra calculated points follow the input");
    }
    std::fflush(stdout);
}

// 第 6 项：ns3000 写法还没有转换规则，每一行都报告并跳过，进程照常就绪。
void scenarioNs3000Syntax(const Paths &paths, const QString &instance, const QString &iniPath)
{
    QProcess calc;
    QByteArray output;
    const bool ready = startChild(&calc, paths.rtcalc,
                                  QStringList() << QStringLiteral("--instance") << instance
                                                << QStringLiteral("--db-config") << iniPath
                                                << QStringLiteral("--expression-syntax")
                                                << QStringLiteral("ns3000")
                                                << QStringLiteral("--run-for-ms")
                                                << QStringLiteral("300"),
                                  &output, "arp_rtcalc (ns3000)");
    expectTrue(ready, "rtcalc with the ns3000 syntax starts");
    expectTrue(calc.waitForFinished(kStartTimeoutMs), "rtcalc with the ns3000 syntax exits");
    output += calc.readAll();
    expectTrue(calc.exitStatus() == QProcess::NormalExit && calc.exitCode() == 0,
               "rtcalc with the ns3000 syntax exit code");
    expectTrue(output.contains("calculations=0 targets=0"),
               "no calculation is registered without conversion rules");
}

// Phase 3 回归：CALC-01（双点遥信 2/3 首周期与次周期一致可用、非法值一致无效）、
// CALC-02（输入点 Test/Substituted/Overflow 聚合向派生点及二级 calc() 级联传播）、
// SCADA-06（CalcProcess 重载撞上瞬时锁库失败不提前 markLoaded，锁释放后自动重试生效）。
void scenarioPhase3CalcRegressions(RtdbMng &front, arp::db::Database *verifier, QProcess *calc,
                                   const Paths &paths, const QString &instance,
                                   const QString &iniPath)
{
    (void)verifier;
    // --- 1. CALC-02：扩展非阻断品质位传播（Test | Substituted | Overflow） ---
    const qint64 expectedQual = arp::scada::quality::Substituted | arp::scada::quality::Test
                                | arp::scada::quality::Overflow;
    expectTrue(writeAnalog(front, 1, 40.0, arp::scada::quality::Substituted)
                   && writeAnalog(front, 2, 10.0,
                                  arp::scada::quality::Test | arp::scada::quality::Overflow),
               "calc02: write inputs with Substituted and Test|Overflow");
    expectTrue(waitUntil([&front, expectedQual]() {
        AnalogValue sum = AnalogValue::empty();
        AnalogValue twice = AnalogValue::empty();
        return front.readYc(kSumPoint, &sum) && sum.REALVALUE == 50.0
               && sum.STATUS == expectedQual
               && front.readYc(kTwicePoint, &twice) && twice.REALVALUE == 100.0
               && twice.STATUS == expectedQual;
    }, kWaitMs), "calc02: Substituted|Test|Overflow propagated to direct and cascaded calc() targets");

    // 输入恢复正常品质（数值不变）时，派生点品质亦须同步回落为 0。
    expectTrue(writeAnalog(front, 1, 40.0, 0) && writeAnalog(front, 2, 10.0, 0),
               "calc02: clear extended quality bits on inputs");
    expectTrue(waitUntil([&front]() {
        AnalogValue sum = AnalogValue::empty();
        AnalogValue twice = AnalogValue::empty();
        return front.readYc(kSumPoint, &sum) && sum.REALVALUE == 50.0 && sum.STATUS == 0
               && front.readYc(kTwicePoint, &twice) && twice.REALVALUE == 100.0
               && twice.STATUS == 0;
    }, kWaitMs), "calc02: derived targets clear extended quality bits when inputs return to Good");

    // --- 2. SCADA-06（CalcProcess 侧）：瞬时锁库导致 build() 失败时不提前推进版本，锁释放后自动重试 ---
    const qint64 dpYxId = 901;
    const qint64 dpTargetYcId = 901;
    const qint64 dpCalcId = 60;
    QString error;
    arp::db::Database blocker;
    expectTrue(blocker.loadFromIni(iniPath, &error) && blocker.open(&error),
               "scada06-calc: open blocker connection");
    expectTrue(blocker.exec(QStringLiteral("BEGIN EXCLUSIVE"), &error),
               "scada06-calc: hold EXCLUSIVE lock during reload");
    expectTrue(front.publishConfigVersion(0) == arp::rtdb::kOk,
               "scada06-calc: publish rollback version 0 while DB locked");
    QThread::msleep(600);  // 超过 200ms busy_timeout，首次 build() 必败并进入退避重试

    expectTrue(blocker.exec(QStringLiteral("DELETE FROM CFGMODIFYINDEXLOG"), &error)
                   && blocker.exec(QStringLiteral("DELETE FROM RTMODIFYONLINE"), &error)
                   && blocker.exec(calculationRow(dpCalcId, QStringLiteral("yx(901) + 10")), &error)
                   && blocker.exec(analogRow(dpTargetYcId, dpCalcId), &error)
                   && blocker.exec(QStringLiteral("COMMIT"), &error),
               "scada06-calc: commit new double-point calculation without bumping configStamp");
    blocker.close();

    DigitalValue dpYx = DigitalValue::empty();
    dpYx.YXSIGNALID = dpYxId;
    dpYx.REALVALUE = 2.0;  // 双点遥信合法合位值 2.0
    dpYx.STATUS = 0;
    dpYx.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    expectTrue(front.writeYx(dpYx) == arp::rtdb::kOk, "calc01: write double-point yx=2.0");

    expectTrue(waitUntil([&front, dpTargetYcId]() {
        return analogIs(front, dpTargetYcId, 12.0, true);
    }, kWaitMs), "scada06-calc & calc01: automatic reload retry succeeded and evaluated yx=2.0 -> 12.0");

    // --- 3. CALC-01：重启 rtcalc 验证双点遥信 2.0/3.0 在首周期（readDirect）与次周期（prefetch）零跳变 ---
    dpYx.REALVALUE = 3.0;  // 双点遥信不确定态 3.0（0..3 合法整数）
    dpYx.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    expectTrue(front.writeYx(dpYx) == arp::rtdb::kOk, "calc01: write double-point yx=3.0");

    arp::rtdb::QueueCursor cursor = front.cursorAtEnd(arp::rtdb::kQueueYc);
    stopChild(calc, nullptr);
    QByteArray restartOut;
    expectTrue(startChild(calc, paths.rtcalc,
                          QStringList() << QStringLiteral("--instance") << instance
                                        << QStringLiteral("--db-config") << iniPath
                                        << QStringLiteral("--period-ms")
                                        << QString::number(kPeriodMs),
                          &restartOut, "arp_rtcalc (calc01 restart)"),
               "calc01: restart rtcalc");
    QThread::msleep(5 * kPeriodMs);
    std::vector<AnalogValue> dpWrites;
    std::uint64_t lost = 0;
    front.readYcSince(&cursor, &dpWrites, 4096, &lost);
    int dpGoodWrites = 0;
    int dpInvalidWrites = 0;
    for (std::size_t i = 0; i < dpWrites.size(); ++i) {
        if (dpWrites[i].YCSIGNALID == dpTargetYcId) {
            if ((dpWrites[i].STATUS & arp::scada::quality::Invalid) != 0) {
                dpInvalidWrites += 1;
            } else if (dpWrites[i].REALVALUE == 13.0) {
                dpGoodWrites += 1;
            }
        }
    }
    expectTrue(dpGoodWrites >= 1 && dpInvalidWrites == 0,
               "calc01: double-point yx=3.0 usable in cycle 1 and cycle 2+ without Invalid glitch");

    // 非法遥信值（5.0）在批量预取周期同样一致判定为不可用（输出 Invalid）。
    dpYx.REALVALUE = 5.0;
    dpYx.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    expectTrue(front.writeYx(dpYx) == arp::rtdb::kOk, "calc01: write illegal yx=5.0");
    expectTrue(waitUntil([&front, dpTargetYcId]() {
        return analogIs(front, dpTargetYcId, 0.0, false);
    }, kWaitMs), "calc01: illegal yx=5.0 marked Invalid in prefetched cycle too");
}

int run(const Paths &paths, int extra)
{
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        std::fprintf(stderr, "%s: cannot create a temporary directory\n", kProgramName);
        return 1;
    }
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("calc_check.db"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("db.ini"));
    writeIni(iniPath, paths.driver, dbPath);
    if (!prepareDatabase(iniPath, paths.schema, paths.fixture, extra)) {
        return 1;
    }

    const QString instance = QStringLiteral("calc_check_%1_%2")
                                 .arg(QCoreApplication::applicationPid())
                                 .arg(QRandomGenerator::global()->generate(), 8, 16,
                                      QLatin1Char('0'));
    const QString queue = QString::number(std::max(256, 2 * extra));
    QProcess host;
    QByteArray hostOutput;
    if (!startChild(&host, paths.host,
                    QStringList() << QStringLiteral("--instance") << instance
                                  << QStringLiteral("--analog") << QString::number(64 + extra)
                                  << QStringLiteral("--digital") << QStringLiteral("64")
                                  << QStringLiteral("--power") << QStringLiteral("16")
                                  << QStringLiteral("--yc-queue") << queue
                                  << QStringLiteral("--yx-queue") << QStringLiteral("256")
                                  << QStringLiteral("--ym-queue") << QStringLiteral("256")
                                  << QStringLiteral("--db-config") << iniPath
                                  << QStringLiteral("--config-poll-ms") << QStringLiteral("100"),
                    &hostOutput, "arp_rtdbmng")) {
        stopChild(&host, nullptr);
        return 1;
    }
    QProcess scada;
    QByteArray scadaOutput;
    QProcess calc;
    QByteArray calcOutput;
    const bool started
        = startChild(&scada, paths.scada,
                     QStringList() << QStringLiteral("--instance") << instance
                                   << QStringLiteral("--db-config") << iniPath,
                     &scadaOutput, "arp_scada")
          && startChild(&calc, paths.rtcalc,
                        QStringList() << QStringLiteral("--instance") << instance
                                      << QStringLiteral("--db-config") << iniPath
                                      << QStringLiteral("--period-ms")
                                      << QString::number(kPeriodMs),
                        &calcOutput, "arp_rtcalc");
    RtdbMng &front = RtdbMng::instance();
    arp::db::Database verifier;
    QString error;
    if (started) {
        expectTrue(front.attachShared(instance.toStdString()) == arp::rtdb::kOk,
                   "front attaches the segment");
        expectTrue(verifier.loadFromIni(iniPath, &error) && verifier.open(&error),
                   "verifier opens the database");
        checkLoad(calcOutput, extra);
        if (g_failed == 0) {
            scenarioValues(front, &verifier);
        }
        if (g_clock.elapsed() < kBudgetMs) {
            scenarioRestart(front, &calc, paths, instance, iniPath);
        }
        if (g_clock.elapsed() < kBudgetMs) {
            scenarioReload(front, &verifier, &calc);
        }
        if (g_clock.elapsed() < kBudgetMs) {
            scenarioInvalidInput(front);
        }
        if (g_clock.elapsed() < kBudgetMs) {
            scenarioStandby(front);
        }
        if (g_clock.elapsed() < kBudgetMs) {
            scenarioLatency(front, extra);
        }
        if (g_clock.elapsed() < kBudgetMs) {
            scenarioNs3000Syntax(paths, instance, iniPath);
        }
        if (g_clock.elapsed() < kBudgetMs) {
            scenarioPhase3CalcRegressions(front, &verifier, &calc, paths, instance, iniPath);
        }
    } else {
        g_failed += 1;
    }
    verifier.close();
    front.close();
    const int calcExit = stopChild(&calc, &calcOutput);
    const int scadaExit = stopChild(&scada, nullptr);
    const int hostExit = stopChild(&host, nullptr);
    if (started && !arp::core::gracefulStopAvailable()) {
        // Windows 上本进程没有控制台（CI 里）：发不出 CTRL_BREAK，只能强制结束，退出时的核对不适用。
        std::printf("%s: info: no console to send CTRL_BREAK, normal exit not checked\n",
                    kProgramName);
    } else if (started) {
        expectTrue(calcExit == 0 && scadaExit == 0 && hostExit == 0,
                   "rtcalc, scada and the host exit normally");
        const QRegularExpression stats(QStringLiteral("arp_rtcalc stopped [^\\n]*"));
        const QRegularExpressionMatch match = stats.match(QString::fromUtf8(calcOutput));
        expectTrue(match.hasMatch(), "rtcalc prints its statistics on exit");
        expectTrue(calcOutput.contains("reorders=1"),
                   "one reorder after calc() found a later calculation");
        if (match.hasMatch()) {
            std::printf("%s: %s\n", kProgramName, match.captured(0).toUtf8().constData());
        }
    }
    if (g_clock.elapsed() >= kBudgetMs) {
        std::fprintf(stderr, "%s: exceeded the %d ms budget\n", kProgramName, kBudgetMs);
        return 1;
    }
    return g_failed == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(kProgramVersion));
    g_clock.start();

    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate(
        "main", "arp_rtcalc 实时计算进程的端到端自检（临时 SQLite 库，合成数据）。"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption(QCommandLineOption(QStringLiteral("host"),
                                        QCoreApplication::translate("main", "arp_rtdbmng 路径"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("scada"),
                                        QCoreApplication::translate("main", "arp_scada 路径"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("rtcalc"),
                                        QCoreApplication::translate("main", "arp_rtcalc 路径"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("driver"), QCoreApplication::translate("main", "arp_db_sqlite 驱动路径"),
        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("schema"), QCoreApplication::translate("main", "01_schema.sql 路径"),
        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("fixture"), QCoreApplication::translate("main", "合成夹具 SQL 路径"),
        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("extra"),
        QCoreApplication::translate("main", "再加这么多个计算点，量一轮的耗时，缺省 0"),
        QStringLiteral("n"), QStringLiteral("0")));
    if (!parser.parse(QCoreApplication::arguments())) {
        const QByteArray text = parser.errorText().toUtf8();
        std::fprintf(stderr, "%s: %s\n", kProgramName, text.constData());
        return 2;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        const QByteArray text = parser.helpText().toUtf8();
        std::fwrite(text.constData(), 1, static_cast<std::size_t>(text.size()), stdout);
        return 0;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        parser.showVersion();
    }
    Paths paths;
    paths.host = parser.value(QStringLiteral("host"));
    paths.scada = parser.value(QStringLiteral("scada"));
    paths.rtcalc = parser.value(QStringLiteral("rtcalc"));
    paths.driver = parser.value(QStringLiteral("driver"));
    paths.schema = parser.value(QStringLiteral("schema"));
    paths.fixture = parser.value(QStringLiteral("fixture"));
    bool extraOk = false;
    const int extra = parser.value(QStringLiteral("extra")).toInt(&extraOk);
    if (paths.host.isEmpty() || paths.scada.isEmpty() || paths.rtcalc.isEmpty()
        || paths.driver.isEmpty() || paths.schema.isEmpty() || paths.fixture.isEmpty()
        || !extraOk || extra < 0) {
        std::fprintf(stderr, "%s: all paths are required, --extra needs an integer >= 0\n",
                     kProgramName);
        return 2;
    }
    const int result = run(paths, extra);
    if (result == 0) {
        std::printf("%s ok\n", kProgramName);
    } else {
        std::fprintf(stderr, "%s failed %d\n", kProgramName, g_failed);
    }
    return result;
}
