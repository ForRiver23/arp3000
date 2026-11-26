// arp_rtdb_capacity_check：实时库容量自检。返回 0 表示全部通过。
//
//   1. 计算规则（arp/rtdb/capacity_plan.h）：点数的 1.5 倍向上取整、下限、封顶；队列深度跟点数上限。
//   2. 容量告警（arp/rtdb/capacity_warning.h）：进程内建一个只有 2 个遥测槽、4 条遥测队列的库，
//      写满后 kNoSlot 报「实时库容量不够」和上限，kQueueFull 报队列深度；间隔内不重报，过了间隔
//      再报时带上这期间又被拒的次数。
//   3. 宿主 arp_rtdbmng（--host）：
//      a. 不给 --db-config：用缺省容量，启动输出写明来源和全部容量；
//      b. 给 SQLite 配置库（--driver、--schema，临时目录里建库并插点）：按行数的 1.5 倍定；
//      c. 同一个库加 --analog、--yx-queue：显式项覆盖，遥测队列跟着新的遥测上限；
//      d. 配置文件不存在：标准错误说明原因，退回缺省容量，照常建段；
//      e. 容量大到一个段装不下：建段失败，退出码 1，标准错误说明原因。
//   5. 宿主重启时段还在用：宿主被强制结束，本进程仍附着并写着值；新宿主接管原来的段（不新建），值还在。
//   4. 配置版本（布局 14）：宿主带 --db-config 常驻时把库里的改库版本写进段头，库里加了一个版本，
//      段头跟着变、计数加一；现场数据心跳停了超过 10 秒算停了，从没写过不算。
// 实例名都用 --instance-auto（进程号加随机后缀），库在 QTemporaryDir 里，自检隔离。

#include "arp/core/service_launch.h"
#include "arp/rtdb/capacity_plan.h"
#include "arp/rtdb/capacity_warning.h"
#include "arp/rtdb/rtdb_mng.h"

#include "arp/db/database.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>

#include <climits>
#include <cstdio>
#include <string>

namespace {

using arp::rtdb::Capacity;
using arp::rtdb::CapacityWarning;
using arp::rtdb::RtdbMng;

const char kProgramName[] = "arp_rtdb_capacity_check";
const char kProgramVersion[] = "2.01beta";
const int kHostTimeoutMs = 20000;

int g_failed = 0;
int g_checks = 0;

void expectTrue(bool cond, const char *name)
{
    g_checks += 1;
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        g_failed += 1;
    }
}

void expectEq(long long actual, long long expected, const char *name)
{
    g_checks += 1;
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%lld expected=%lld\n", kProgramName, name,
                     actual, expected);
        g_failed += 1;
    }
}

void expectContains(const QString &text, const QString &part, const char *name)
{
    g_checks += 1;
    if (!text.contains(part)) {
        const QByteArray bytes = text.toUtf8();
        const QByteArray wanted = part.toUtf8();
        std::fprintf(stderr, "%s: FAIL %s: [%s] not in [%s]\n", kProgramName, name,
                     wanted.constData(), bytes.constData());
        g_failed += 1;
    }
}

void checkPlan()
{
    arp::rtdb::PointCounts counts;
    Capacity limits = arp::rtdb::pointLimitsFor(counts);
    expectEq(limits.analogPoints, arp::rtdb::kMinAnalogPoints, "empty config: analog floor");
    expectEq(limits.digitalPoints, arp::rtdb::kMinDigitalPoints, "empty config: digital floor");
    expectEq(limits.powerPoints, arp::rtdb::kMinPowerPoints, "empty config: power floor");
    expectEq(limits.ycQueue, 0, "point limits leave queues alone");

    counts.analog = 1000;
    counts.digital = 3001;
    counts.power = 200;
    limits = arp::rtdb::pointLimitsFor(counts);
    expectEq(limits.analogPoints, 1500, "1000 analog points -> 1500");
    expectEq(limits.digitalPoints, 4502, "3001 digital points -> 4502 (rounded up)");
    expectEq(limits.powerPoints, 300, "200 power points -> 300");

    counts.analog = -5;
    counts.digital = 2000000000LL;
    counts.power = 5000000000LL;
    limits = arp::rtdb::pointLimitsFor(counts);
    expectEq(limits.analogPoints, arp::rtdb::kMinAnalogPoints, "negative count -> floor");
    expectEq(limits.digitalPoints, INT_MAX, "count beyond 2/3 of int -> int max");
    expectEq(limits.powerPoints, INT_MAX, "count beyond int -> int max");

    Capacity fallback = arp::rtdb::defaultPointLimits();
    expectEq(fallback.analogPoints, 20000, "default analog");
    expectEq(fallback.digitalPoints, 40000, "default digital");
    expectEq(fallback.powerPoints, 5000, "default power");
    arp::rtdb::setQueueDepths(&fallback);
    expectEq(fallback.ycQueue, 20000, "yc queue follows analog");
    expectEq(fallback.yxQueue, 40000, "yx queue follows digital");
    expectEq(fallback.soeQueue, 40000, "soe queue follows digital");
    expectEq(fallback.ackQueue, 40000, "ack queue follows digital");
    expectEq(fallback.ymQueue, 5000, "ym queue follows power");
    expectEq(fallback.commandQueue, 256, "command queue fixed");
    expectEq(fallback.controlResultQueue, 256, "control result queue fixed");
    expectEq(fallback.controlDownQueue, 256, "control down queue fixed");
    expectEq(fallback.manualQueue, 64, "manual queue fixed");

    Capacity small;
    small.analogPoints = 10;
    small.powerPoints = 0;
    arp::rtdb::setQueueDepths(&small);
    expectEq(small.ycQueue, arp::rtdb::kMinQueueDepth, "small table keeps the queue floor");
    expectEq(small.ymQueue, arp::rtdb::kMinQueueDepth, "no power points keeps the queue floor");
}

arp::rtdb::AnalogValue analogValue(std::int64_t id)
{
    arp::rtdb::AnalogValue value = arp::rtdb::AnalogValue();
    value.YCSIGNALID = id;
    value.REALVALUE = 1.0;
    return value;
}

void checkWarning()
{
    RtdbMng &db = RtdbMng::instance();
    Capacity capacity;
    capacity.analogPoints = 2;
    capacity.ycQueue = 4;
    expectEq(db.open(capacity), arp::rtdb::kOk, "in-process open");
    const Capacity seen = db.capacity();
    expectEq(seen.analogPoints, 2, "capacity() reports the analog limit");
    expectEq(seen.ycQueue, 4, "capacity() reports the yc queue depth");

    const qint64 intervalMs = 300;
    CapacityWarning warning(&db, intervalMs);
    QString text;
    expectTrue(!warning.note(CapacityWarning::Target::Analog, arp::rtdb::kOk, 1, &text),
               "kOk is not reported");
    expectTrue(!warning.noteBatch(CapacityWarning::Target::Analog, arp::rtdb::kNoSlot, 0, &text),
               "a batch with nothing rejected is not reported");

    expectEq(db.writeYc(analogValue(1)), arp::rtdb::kOk, "point 1 written");
    expectEq(db.writeYc(analogValue(2)), arp::rtdb::kOk, "point 2 written");
    const arp::rtdb::WriteStatus third = db.writeYc(analogValue(3));
    expectEq(third, arp::rtdb::kNoSlot, "point 3 has no slot");
    expectTrue(warning.note(CapacityWarning::Target::Analog, third, 3, &text),
               "first kNoSlot is reported at once");
    expectContains(text, QStringLiteral("实时库容量不够"), "kNoSlot text says capacity");
    expectContains(text, QStringLiteral("遥测点数已到上限 2"), "kNoSlot text gives the limit");
    expectContains(text, QStringLiteral("点 3 "), "kNoSlot text names the point");
    expectContains(text, QStringLiteral("--analog"), "kNoSlot text names the host option");

    expectTrue(!warning.note(CapacityWarning::Target::Analog, arp::rtdb::kNoSlot, 4, &text),
               "second kNoSlot within the interval is held back");
    expectTrue(!warning.noteBatch(CapacityWarning::Target::Analog, arp::rtdb::kNoSlot, 2, &text),
               "batch kNoSlot within the interval is held back");

    expectEq(db.writeYc(analogValue(1)), arp::rtdb::kOk, "queue fills: 3");
    expectEq(db.writeYc(analogValue(2)), arp::rtdb::kOk, "queue fills: 4");
    const arp::rtdb::WriteStatus full = db.writeYc(analogValue(1));
    expectEq(full, arp::rtdb::kQueueFull, "fifth entry finds the queue full");
    expectTrue(warning.note(CapacityWarning::Target::Analog, full, 1, &text),
               "queue full is reported separately from kNoSlot");
    expectContains(text, QStringLiteral("遥测队列满（深度 4）"), "queue text gives the depth");
    expectContains(text, QStringLiteral("--yc-queue"), "queue text names the host option");

    QThread::msleep(static_cast<unsigned long>(intervalMs + 100));
    expectTrue(warning.noteBatch(CapacityWarning::Target::Analog, arp::rtdb::kNoSlot, 5, &text),
               "after the interval kNoSlot is reported again");
    expectContains(text, QStringLiteral("成批写入中有 5 条"), "batch text gives the count");
    expectContains(text, QStringLiteral("又有 3 次"), "held-back count is carried over");

    CapacityWarning zeroPointWarning(&db, intervalMs);
    expectTrue(zeroPointWarning.note(CapacityWarning::Target::Analog, arp::rtdb::kNoSlot, 0, &text),
               "point id 0 is reported");
    expectContains(text, QStringLiteral("点 0 "), "point id 0 is not treated as a batch");

    db.close();
    Capacity queueCaps;
    queueCaps.commandQueue = 16;
    queueCaps.controlDownQueue = 32;
    queueCaps.ackQueue = 64;
    queueCaps.manualQueue = 8;
    expectEq(db.open(queueCaps), arp::rtdb::kOk, "open for queue-only targets");
    CapacityWarning queueWarning(&db, intervalMs);
    expectTrue(queueWarning.note(CapacityWarning::Target::Command, arp::rtdb::kQueueFull, 10, &text),
               "command queue full warning");
    expectContains(text, QStringLiteral("命令队列满（深度 16）"), "command queue depth");
    expectContains(text, QStringLiteral("--command-queue"), "command queue option");
    expectTrue(
        queueWarning.note(CapacityWarning::Target::ControlDown, arp::rtdb::kQueueFull, 11, &text),
        "control down queue full warning");
    expectContains(text, QStringLiteral("遥控下行队列满（深度 32）"), "control down queue depth");
    expectContains(text, QStringLiteral("--control-down-queue"), "control down queue option");
    expectTrue(queueWarning.note(CapacityWarning::Target::Ack, arp::rtdb::kQueueFull, 12, &text),
               "ack queue full warning");
    expectContains(text, QStringLiteral("变位确认队列满（深度 64）"), "ack queue depth");
    expectContains(text, QStringLiteral("--ack-queue"), "ack queue option");
    expectTrue(queueWarning.note(CapacityWarning::Target::Manual, arp::rtdb::kQueueFull, 13, &text),
               "manual queue full warning");
    expectContains(text, QStringLiteral("人工操作队列满（深度 8）"), "manual queue depth");
    expectContains(text, QStringLiteral("--manual-queue"), "manual queue option");
    db.close();
    expectEq(db.capacity().analogPoints, 0, "capacity() is zero after close");
}

struct HostRun {
    int exitCode;
    QString out;
    QString err;
};

HostRun runHost(const QString &host, const QStringList &args)
{
    HostRun run;
    run.exitCode = -1;
    QProcess process;
    QString program;
    QStringList launchArgs;
    arp::core::resolveServiceLaunch(host,
                                    QStringList() << QStringLiteral("--instance-auto")
                                                  << QStringLiteral("--run-for-ms")
                                                  << QStringLiteral("50") << args,
                                    &program, &launchArgs);
    process.start(program, launchArgs);
    if (!process.waitForFinished(kHostTimeoutMs)) {
        process.kill();
        process.waitForFinished(kHostTimeoutMs);
        run.err = QStringLiteral("host did not finish");
        return run;
    }
    run.exitCode = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    // Windows 上子进程的标准输出是文本模式，行尾是 CRLF；统一成 LF 再核对。
    run.out = QString::fromUtf8(process.readAllStandardOutput()).remove(QLatin1Char('\r'));
    run.err = QString::fromUtf8(process.readAllStandardError()).remove(QLatin1Char('\r'));
    return run;
}

void writeIni(const QString &path, const QString &driver, const QString &database)
{
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QByteArray text;
        text += "driver=sqlite\n";
        text += "library=" + driver.toUtf8() + "\n";
        text += "host=\nport=0\n";
        text += "database=" + database.toUtf8() + "\n";
        text += "user=\n";
        file.write(text);
    }
}

// 插 count 行。columns 第一列是主键、第二列是名称，其余 NOT NULL 列都填 0。
bool insertPoints(arp::db::Database *db, const char *table, const QStringList &columns, int count,
                  QString *error)
{
    QStringList quoted;
    QStringList marks;
    for (const QString &column : columns) {
        quoted << arp::db::SqlDialect::quote(column);
        marks << QStringLiteral("?");
    }
    const QString sql = QStringLiteral("INSERT INTO %1 (%2) VALUES (%3)")
                            .arg(arp::db::SqlDialect::quote(QString::fromLatin1(table)),
                                 quoted.join(QStringLiteral(", ")),
                                 marks.join(QStringLiteral(", ")));
    for (int id = 1; id <= count; ++id) {
        QList<arp::DbParam> params;
        params << arp::DbParam::integerParam(id)
               << arp::DbParam::text(QStringLiteral("点%1").arg(id));
        for (int i = 2; i < columns.size(); ++i) {
            params << arp::DbParam::integerParam(0);
        }
        if (!db->execParams(sql, params, error)) {
            return false;
        }
    }
    return true;
}

bool buildConfig(const QString &ini, const QString &schema, QString *error)
{
    arp::db::Database db;
    int statements = 0;
    if (!db.loadFromIni(ini, error) || !db.open(error)
        || !db.execScript(schema, &statements, error) || !db.beginTransaction(error)) {
        return false;
    }
    const QStringList analog = QStringList()
        << "YCSIGNALID" << "YCSIGNALNAME" << "SITEID" << "BAYID" << "PROPERTY" << "SIGNALGRADE"
        << "TYPE" << "NODEALIAID" << "UNITID" << "UNITMODELID" << "POINTID" << "ALARMAVAILBLE"
        << "ALARMTOP" << "ALARMTOPDEATH" << "ALARMBOTTOM" << "ALARMBOTTOMDEATH" << "ALARMGRADE"
        << "ALARMHITOP" << "ALARMHITOPDEATH" << "ALARMLOWBOTTOM" << "ALARMLOWBOTTOMDEATH"
        << "ALARMCHANGEVALUE" << "PTORCT" << "TIMESPARA" << "ADDPARA" << "SIGUNITNAMEID"
        << "SENSITY" << "CALCID" << "STOREMODE" << "LINKCTRLID" << "SCALE" << "SCOPE"
        << "YCMAXVALUE";
    const QStringList digital = QStringList()
        << "YXSIGNALID" << "YXSIGNALNAME" << "SITEID" << "BAYID" << "EQUIPID" << "PROPERTY"
        << "TYPE" << "NODEALIAID" << "UNITID" << "UNITMODELID" << "POINTTYPE" << "POINTID"
        << "ALARMFLAGOPEN" << "ALARMFLAGCLOSE" << "CALCID" << "ALWAYSONOFF" << "OPENALWAYSONOFF"
        << "CLOSEALWAYSONOFF";
    const QStringList power = QStringList()
        << "YMSIGNALID" << "YMSIGNALNAME" << "SITEID" << "BAYID" << "EQUIPID" << "NODEALIAID"
        << "UNITID" << "UNITMODELID" << "POINTID" << "PROPERTY" << "TYPE" << "INITVALUE"
        << "MAXVALUE" << "PTORCT" << "TIMESPARA" << "ADDPARA" << "SIGUNITNAMEID" << "SENSITY"
        << "STOREMODE" << "SCALE";
    return insertPoints(&db, "RTANALOG", analog, 1500, error)
        && insertPoints(&db, "RTDIGITAL", digital, 10, error)
        && insertPoints(&db, "RTPOWER", power, 300, error) && db.commitTransaction(error);
}

// 用 checkHost 建好的配置库，定义在后面。
void checkConfigVersion(const QString &host, const QString &ini);

void checkHost(const QString &host, const QString &driver, const QString &schema)
{
    const HostRun plain = runHost(host, QStringList());
    expectEq(plain.exitCode, 0, "host without --db-config exits 0");
    expectContains(plain.out, QStringLiteral("capacity source=default reason=no-db-config"),
                   "without --db-config the source is the default");
    expectContains(plain.out,
                   QStringLiteral("analog=20000 digital=40000 power=5000 yc-queue=20000 "
                                  "yx-queue=40000 soe-queue=40000 ack-queue=40000 ym-queue=5000 "
                                  "command-queue=256 control-result-queue=256 "
                                  "control-down-queue=256 manual-queue=64"),
                   "default capacity printed in full");
    expectContains(plain.out, QStringLiteral("ARP_READY"), "default capacity segment created");
    expectTrue(plain.out.indexOf(QStringLiteral("capacity analog=")) >= 0
                   && plain.out.indexOf(QStringLiteral("capacity analog="))
                          < plain.out.indexOf(QStringLiteral("ARP_READY")),
               "capacity is printed before the ready line");

    QTemporaryDir dir;
    expectTrue(dir.isValid(), "temporary directory");
    const QString ini = dir.filePath(QStringLiteral("database.ini"));
    writeIni(ini, driver, dir.filePath(QStringLiteral("config.db")));
    QString error;
    const bool built = buildConfig(ini, schema, &error);
    if (!built) {
        const QByteArray text = error.toUtf8();
        std::fprintf(stderr, "%s: building the configuration database: %s\n", kProgramName,
                     text.constData());
    }
    expectTrue(built, "configuration database built");

    const HostRun sized = runHost(host, QStringList() << QStringLiteral("--db-config") << ini);
    expectEq(sized.exitCode, 0, "host with --db-config exits 0");
    expectContains(sized.out,
                   QStringLiteral("capacity source=configuration RTANALOG=1500 RTDIGITAL=10 "
                                  "RTPOWER=300\n"),
                   "row counts printed");
    expectContains(sized.out,
                   QStringLiteral("analog=2250 digital=1024 power=450 yc-queue=2250 "
                                  "yx-queue=1024 soe-queue=1024 ack-queue=1024 ym-queue=450 "
                                  "command-queue=256"),
                   "capacity is 1.5 times the rows, with floors");
    expectContains(sized.out, QStringLiteral("ARP_READY"), "configured segment created");

    const HostRun overridden =
        runHost(host, QStringList() << QStringLiteral("--db-config") << ini
                                    << QStringLiteral("--analog") << QStringLiteral("3000")
                                    << QStringLiteral("--yx-queue") << QStringLiteral("77"));
    expectEq(overridden.exitCode, 0, "host with overrides exits 0");
    expectContains(overridden.out, QStringLiteral("command-line=analog,yx-queue"),
                   "overrides are listed");
    expectContains(overridden.out,
                   QStringLiteral("analog=3000 digital=1024 power=450 yc-queue=3000 yx-queue=77 "),
                   "explicit items win, the yc queue follows the new analog limit");

    const HostRun missing = runHost(
        host, QStringList() << QStringLiteral("--db-config")
                            << dir.filePath(QStringLiteral("no-such.ini")));
    expectEq(missing.exitCode, 0, "unreachable configuration still starts the host");
    expectContains(missing.err, QStringLiteral("using the default capacity"),
                   "unreachable configuration is explained on stderr");
    expectContains(missing.out, QStringLiteral("source=default reason=db-unavailable"),
                   "unreachable configuration falls back to the default");
    expectContains(missing.out, QStringLiteral("analog=20000 "), "fallback capacity used");

    const HostRun huge =
        runHost(host, QStringList() << QStringLiteral("--analog") << QStringLiteral("2000000000"));
    expectEq(huge.exitCode, 1, "oversized capacity fails to create");
    expectContains(huge.err, QStringLiteral("capacity too large"), "oversized capacity explained");
    expectContains(huge.out, QStringLiteral("analog=2000000000 "),
                   "the requested capacity is printed before the failure");

    QProcess help;
    QString helpProg;
    QStringList helpArgs;
    arp::core::resolveServiceLaunch(host, QStringList() << QStringLiteral("--help"), &helpProg,
                                    &helpArgs);
    help.start(helpProg, helpArgs);
    help.waitForFinished(kHostTimeoutMs);
    expectContains(QString::fromUtf8(help.readAllStandardOutput()), QStringLiteral("--db-config"),
                   "--help lists --db-config");
    checkConfigVersion(host, ini);
}

bool waitForReady(QProcess *process, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    QByteArray output;
    while (clock.elapsed() < timeoutMs) {
        process->waitForReadyRead(100);
        output += process->readAllStandardOutput();
        if (output.contains("ARP_READY")) {
            return true;
        }
        if (process->state() == QProcess::NotRunning) {
            return false;
        }
    }
    return false;
}

bool waitForStamp(RtdbMng &db, std::int64_t version, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < timeoutMs) {
        if (db.configStamp().generation != 0 && db.configStamp().version == version) {
            return true;
        }
        QThread::msleep(50);
    }
    return false;
}

void checkConfigVersion(const QString &host, const QString &ini)
{
    const QString instance = QStringLiteral("rtdb_cap_%1_%2")
                                 .arg(QCoreApplication::applicationPid())
                                 .arg(QRandomGenerator::global()->generate(), 8, 16,
                                      QLatin1Char('0'));
    QProcess process;
    QString program;
    QStringList launchArgs;
    arp::core::resolveServiceLaunch(host,
                                    QStringList() << QStringLiteral("--instance") << instance
                                                  << QStringLiteral("--db-config") << ini
                                                  << QStringLiteral("--config-poll-ms")
                                                  << QStringLiteral("100")
                                                  << QStringLiteral("--run-for-ms")
                                                  << QStringLiteral("15000"),
                                    &program, &launchArgs);
    process.start(program, launchArgs);
    expectTrue(waitForReady(&process, kHostTimeoutMs), "config: host with --db-config ready");
    RtdbMng &db = RtdbMng::instance();
    expectEq(db.attachShared(instance.toStdString()), arp::rtdb::kOk, "config: attach");
    expectTrue(waitForStamp(db, 0, 5000), "config: header carries version 0 for an empty log");
    const std::uint32_t before = db.configStamp().generation;
    expectTrue(before >= 1, "config: host published before ARP_READY");

    arp::db::Database writer;
    QString error;
    const bool inserted =
        writer.loadFromIni(ini, &error) && writer.open(&error)
        && writer.exec(QStringLiteral("INSERT INTO \"CFGMODIFYINDEXLOG\" (\"ID\", \"INDEXID\", "
                                      "\"MODIFYTIME\", \"SAVEHISTORY\", \"MODIFYUSER\", \"SAVEUSER\", "
                                      "\"INDEXTYPE\") VALUES (1, 7, '2026-11-17 08:00:00', 1, "
                                      "'check', 'check', 1)"),
                       &error);
    writer.close();
    expectTrue(inserted, "config: a version is committed");
    expectTrue(waitForStamp(db, 7, 5000), "config: header follows the new version");
    expectEq(db.configStamp().generation, before + 1, "config: generation counts the change");

    const std::int64_t now = QDateTime::currentMSecsSinceEpoch();
    expectTrue(!db.dataStale(now), "beat: never written is not stale");
    expectEq(db.beatData(now - arp::rtdb::kDataSilentMs - 1000), arp::rtdb::kOk, "beat: write old");
    expectTrue(db.dataStale(now), "beat: silent longer than the limit is stale");
    expectEq(db.beatData(now), arp::rtdb::kOk, "beat: write fresh");
    expectTrue(!db.dataStale(now), "beat: fresh is not stale");
    db.close();

    process.terminate();
    if (!process.waitForFinished(5000)) {
        process.kill();
        process.waitForFinished(5000);
    }
    const QString out = QString::fromUtf8(process.readAllStandardOutput());
    expectContains(out, QStringLiteral("config version=7"), "config: host logs the new version");
}

void checkAdopt(const QString &host)
{
    const QString instance = QStringLiteral("rtdb_adopt_%1_%2")
                                 .arg(QCoreApplication::applicationPid())
                                 .arg(QRandomGenerator::global()->generate(), 8, 16,
                                      QLatin1Char('0'));
    const QStringList args = QStringList() << QStringLiteral("--instance") << instance
                                           << QStringLiteral("--analog") << QStringLiteral("64")
                                           << QStringLiteral("--run-for-ms")
                                           << QStringLiteral("15000");
    QString adoptProg;
    QStringList adoptArgs;
    arp::core::resolveServiceLaunch(host, args, &adoptProg, &adoptArgs);
    QProcess first;
    first.start(adoptProg, adoptArgs);
    expectTrue(waitForReady(&first, kHostTimeoutMs), "adopt: first host ready");
    RtdbMng &db = RtdbMng::instance();
    expectEq(db.attachShared(instance.toStdString()), arp::rtdb::kOk, "adopt: attach");
    arp::rtdb::AnalogValue value = arp::rtdb::AnalogValue();
    value.YCSIGNALID = 42;
    value.REALVALUE = 12.5;
    expectEq(db.writeYc(value), arp::rtdb::kOk, "adopt: value written");
    // 宿主崩溃（强制结束）：本进程还附着着，段留着。
    first.kill();
    first.waitForFinished(5000);

    QProcess second;
    second.start(adoptProg, adoptArgs);
    QElapsedTimer clock;
    clock.start();
    QByteArray output;
    while (clock.elapsed() < kHostTimeoutMs && !output.contains("ARP_READY")
           && second.state() != QProcess::NotRunning) {
        second.waitForReadyRead(100);
        output += second.readAllStandardOutput();
    }
    expectTrue(output.contains("ARP_READY"), "adopt: restarted host ready");
    expectTrue(output.contains("adopted the existing segment"),
               "adopt: restarted host takes over the segment in use");
    arp::rtdb::AnalogValue read = arp::rtdb::AnalogValue();
    expectTrue(db.readYc(42, &read) && read.REALVALUE == 12.5,
               "adopt: the value survives the host restart");
    value.REALVALUE = 13.5;
    expectEq(db.writeYc(value), arp::rtdb::kOk, "adopt: writing goes on");
    second.terminate();
    if (!second.waitForFinished(5000)) {
        second.kill();
        second.waitForFinished(5000);
    }
    db.close();
}

QString valueAfter(const QStringList &args, const char *name)
{
    const int index = args.indexOf(QString::fromLatin1(name));
    return index >= 0 && index + 1 < args.size() ? args.at(index + 1) : QString();
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.contains(QStringLiteral("--help"))) {
        std::printf("Usage: %s --host <arp_rtdbmng> --driver <arp_db_sqlite> --schema <sql>\n"
                    "Checks the capacity rules, the capacity warnings and how arp_rtdbmng\n"
                    "sizes the realtime database from the configuration database.\n",
                    kProgramName);
        return 0;
    }
    if (args.contains(QStringLiteral("--version"))) {
        std::printf("%s %s\n", kProgramName, kProgramVersion);
        return 0;
    }
    const QString host = valueAfter(args, "--host");
    const QString driver = valueAfter(args, "--driver");
    const QString schema = valueAfter(args, "--schema");
    if (host.isEmpty() || driver.isEmpty() || schema.isEmpty()) {
        std::fprintf(stderr, "%s: --host, --driver and --schema are required\n", kProgramName);
        return 2;
    }

    checkPlan();
    checkWarning();
    checkHost(host, driver, schema);
    checkAdopt(host);

    if (g_failed != 0) {
        std::fprintf(stderr, "%s: %d of %d checks failed\n", kProgramName, g_failed, g_checks);
        return 1;
    }
    std::printf("%s: all %d checks passed\n", kProgramName, g_checks);
    return 0;
}
