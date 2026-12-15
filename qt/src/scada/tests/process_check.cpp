// arp_scada_process_check：arp_scada 进程与事件入库的端到端自检。返回 0 表示全部通过。
//
// 临时 SQLite 库由 01_schema.sql 与 synthetic_fixture.sql 建成（全部是合成数据）。
// 起 arp_rtdbmng 与 arp_scada 两个子进程。本进程扮演前置与人机：
//   1. 遥信变位、SOE、越限遥测写进实时库，核对 HTCOSLOG、HTSOELOG、HTBREAKLIMITLOG 行与列值；
//   2. 遥控选择、执行经运行库下发（popControlDown），前置回执成功后写 HTOPERATIONLOG，
//      三行都记命令里的操作人、监护人与操作票；人机用结果队列的只读游标读到 scada 的结论
//      （选择成功、执行成功、没选择就执行被拒、装置拒绝选择），带票号与文字；选择的回执不再记「未执行」；
//   3. HTLOCALID 序号递增且与事件表的最大序号一致；
//   4. 库断开（本进程持有 EXCLUSIVE 锁）时事件留在内存缓冲，恢复后补写，序号连续，不丢。
//   5. 遥脉：前置 writeYm 写累计量，scada 取空遥脉队列，断面是最后一条。
//   6. 设点：超出范围的不下发；选择、执行原样下发 CONTROLTYPE、SETTINGVALUE，回执后 HTOPERATIONLOG 记值。
//   7. 人工置数与封锁：置数后断面是人工值（Substituted），现场值不覆盖、缺省不出告警，
//      取消恢复最近现场值；封锁冻结（Blocked），解除后现场在封锁期间的变位照常出 COS；
//      拒绝的命令也记 HTOPERATIONLOG；scada 被强制结束再起，置数保持（缺省），期间的现场值
//      在取消后恢复；本机配置 keep=false 时重启后自动取消并记一条；alarm=true 时置数值越限
//      出告警，事件名带置数标记。
//   8. 节点角色：段头角色为备时变位不出事件、确认照常写库；由备变主后按断面重置运行库，
//      之后的变位照常出事件，序号接着库里的编。
//   9. 五防放行的统一规则（有无五防、闭锁投入与退出、NEEDWFCHECK 0 与 1、WFINVALIDYK）：被拒的不下发、
//      记原因与违反的规则和提示；通过的、不查五防的照常下发；不可用按设置放行、闭锁退出放过的都写明。
// 总超时 60 秒。--help、--version 与 CTest 都用同一组路径参数。

#include "arp/core/process_stop.h"
#include "arp/core/service_launch.h"
#include "arp/rtdb/rtdb_mng.h"

#include "arp/db/database.h"

#include <QByteArray>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QProcess>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace {

using arp::db::Database;
using arp::rtdb::AckValue;
using arp::rtdb::AnalogValue;
using arp::rtdb::CommandValue;
using arp::rtdb::ControlResult;
using arp::rtdb::DigitalValue;
using arp::rtdb::PowerValue;
using arp::rtdb::RtdbMng;
using arp::rtdb::SoeValue;
using arp::rtdb::WriteStatus;
using arp::rtdb::kOk;

const char kProgramName[] = "arp_scada_process_check";
const char kProgramVersion[] = "2.01beta";
const int kBudgetMs = 90000;
const int kStartTimeoutMs = 20000;
const int kWaitMs = 15000;
const qint64 kSetpointId = 900;

int g_failed = 0;
QElapsedTimer g_clock;

void expectTrue(bool cond, const char *name)
{
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        g_failed += 1;
    }
}

void expectEq(long long actual, long long expected, const char *name)
{
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%lld expected=%lld\n",
                     kProgramName, name, actual, expected);
        g_failed += 1;
    }
}

void expectStatus(WriteStatus actual, WriteStatus expected, const char *name)
{
    expectEq(static_cast<long long>(actual), static_cast<long long>(expected), name);
}

// 收尾停宿主。Linux 上被强制结束的宿主会留下 System V 段（下次同名建段才回收），
// 所以先发 SIGTERM，让它自己释放段；Windows 的命名映射随进程结束由系统回收，直接结束。
void stopHost(QProcess *host)
{
#ifndef _WIN32
    host->terminate();
    if (host->waitForFinished(5000)) {
        return;
    }
#endif
    host->kill();
    host->waitForFinished(5000);
}

// 查询结果：每行是一个字符串列表。
struct RowSet {
    QList<QStringList> rows;
};

int onRow(void *user, int columns, const char *const *names, const char *const *values)
{
    (void)names;
    RowSet *out = static_cast<RowSet *>(user);
    QStringList row;
    for (int i = 0; i < columns; ++i) {
        row << (values[i] == nullptr ? QString() : QString::fromUtf8(values[i]));
    }
    out->rows << row;
    return 0;
}

bool runQuery(arp::db::Database *db, const QString &sql, QList<QStringList> *out)
{
    RowSet set;
    QString error;
    if (!db->query(sql, onRow, &set, &error)) {
        return false;
    }
    *out = set.rows;
    return true;
}

qint64 countOf(arp::db::Database *db, const QString &table, const QString &where)
{
    QList<QStringList> rows;
    const QString sql = where.isEmpty()
        ? QStringLiteral("SELECT COUNT(*) FROM %1").arg(table)
        : QStringLiteral("SELECT COUNT(*) FROM %1 WHERE %2").arg(table, where);
    if (!runQuery(db, sql, &rows) || rows.isEmpty()) {
        return -1;
    }
    return rows.first().first().toLongLong();
}

// 读子进程输出直到出现 token 或超时。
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

bool waitUntil(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (!predicate()) {
        if (clock.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents();
        QThread::msleep(100);
    }
    return true;
}

void writeIni(const QString &path, const QString &driverPath, const QString &dbPath)
{
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QByteArray text;
        text += "driver=sqlite\n";
        text += "library=" + driverPath.toUtf8() + "\n";
        text += "host=\n";
        text += "port=0\n";
        text += "database=" + dbPath.toUtf8() + "\n";
        text += "user=\n";
        file.write(text);
        file.close();
    }
}

struct Paths {
    QString host;
    QString scada;
    QString driver;
    QString schema;
    QString fixture;
};

// 第 1 项：遥信变位、SOE、越限遥测进库，行与列值正确，断面品质回写。
void scenarioEvents(RtdbMng &front, arp::db::Database *verifier, qint64 yxId, qint64 ycId, double limit)
{
    const qint64 before = countOf(verifier, QStringLiteral("HTCOSLOG"), QString());
    expectStatus(front.writeYx(DigitalValue{yxId, 0.0, 0, 1700000000000LL, 0}), kOk,
                 "front: yx change 0");
    expectStatus(front.writeYx(DigitalValue{yxId, 1.0, 0, 1700000001000LL, 0}), kOk,
                 "front: yx change 1");
    expectStatus(front.writeYx(DigitalValue{yxId, 0.0, 0, 1700000002000LL, 0}), kOk,
                 "front: yx change 0 again");
    expectStatus(front.writeSoe(SoeValue{yxId, 0.0, 0, 1700000002500LL}), kOk,
                 "front: soe entry");
    expectStatus(front.writeYc(AnalogValue{ycId, limit + 10.0, 0, 1700000003000LL, 0}), kOk,
                 "front: analog over limit");

    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTCOSLOG"), QStringLiteral("YXID = %1").arg(yxId))
               >= 2;
    }, kWaitMs), "scada wrote change-of-state rows");
    expectTrue(countOf(verifier, QStringLiteral("HTCOSLOG"), QString()) > before,
               "cos table grew");

    QList<QStringList> cos;
    expectTrue(runQuery(verifier,
                        QStringLiteral("SELECT LOCALID, YXID, NEWVALUE, STARTTIME "
                                       "FROM HTCOSLOG WHERE YXID = %1 ORDER BY LOCALID")
                            .arg(yxId),
                        &cos),
               "query cos rows");
    for (int i = 1; i < cos.size(); ++i) {
        expectTrue(cos[i][0].toLongLong() > cos[i - 1][0].toLongLong(),
                   "cos LOCALID increases");
    }

    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTSOELOG"), QStringLiteral("YXID = %1").arg(yxId))
               >= 1;
    }, kWaitMs), "scada wrote soe row");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTBREAKLIMITLOG"),
                       QStringLiteral("SIGNALID = %1").arg(ycId)) >= 1;
    }, kWaitMs), "scada wrote break-limit row");

    QList<QStringList> limits;
    expectTrue(runQuery(verifier,
                        QStringLiteral("SELECT SIGTYPE, SIGNALID, BREAKLIMITTYPE, ENDTIME "
                                       "FROM HTBREAKLIMITLOG WHERE SIGNALID = %1")
                            .arg(ycId),
                        &limits),
               "query limit rows");
    if (!limits.isEmpty()) {
        expectEq(limits.first()[0].toLongLong(), 1, "limit row SIGTYPE is analog");
        expectTrue(limits.first()[2].toLongLong() != 0, "limit row carries a limit type");
    }

    // 越限状态回写到遥测断面：越限时 BREAKLIMIT 非零。
    AnalogValue limitImage{0, 0.0, 0, 0, 0};
    expectTrue(front.readYc(ycId, &limitImage), "front reads analog image back");
    expectTrue(limitImage.BREAKLIMIT != 0, "analog image carries the break-limit state");

    // 断面回写：最后一次写入的是 0，运行库的值与段里读回的一致。
    DigitalValue image{0, 0.0, 0, 0, 0};
    expectTrue(front.readYx(yxId, &image), "front reads yx image back");
    expectTrue(image.REALVALUE == 0.0, "yx image holds the last value");
}

// 遥控请求（人机写进命令队列）。没用到的字段（五防结果、操作人等）都是 0。
CommandValue makeCommand(qint64 ctrlId, qint64 controlType, qint64 operType, double setting,
                         qint64 step)
{
    CommandValue command = CommandValue();
    command.CTRLSIGNALID = ctrlId;
    command.CONTROLTYPE = controlType;
    command.OPERTYPE = operType;
    command.SETTINGVALUE = setting;
    command.controlStep = step;
    return command;
}

// 第 2 项：遥控选择、执行经运行库下发；前置回执成功后写 HTOPERATIONLOG。
// 前置的回执（装置对一个阶段的结果）。
ControlResult makeReceipt(qint64 ctrlId, qint64 step, qint64 resultCode, qint64 when)
{
    ControlResult receipt = ControlResult();
    receipt.CTRLSIGNALID = ctrlId;
    receipt.controlStep = step;
    receipt.resultCode = resultCode;
    receipt.CURRENTTIMETAG = when;
    return receipt;
}

// 人机的只读游标：等 scada 写出 (ctrlId, step) 的下一条结论（前置的回执跳过）。
bool nextOutcome(RtdbMng &front, arp::rtdb::QueueCursor *cursor, qint64 ctrlId, qint64 step,
                 ControlResult *out)
{
    return waitUntil([&]() {
        std::vector<ControlResult> results;
        std::uint64_t lost = 0;
        front.readControlResultSince(cursor, &results, 32, &lost);
        for (const ControlResult &result : results) {
            if (result.source == arp::rtdb::ControlResultSourceScada
                && result.CTRLSIGNALID == ctrlId && result.controlStep == step) {
                *out = result;
                return true;
            }
        }
        return false;
    }, kWaitMs);
}

std::string reasonOf(const ControlResult &result)
{
    return arp::rtdb::utf8Field(result.reason, sizeof(result.reason));
}

void scenarioControl(RtdbMng &front, arp::db::Database *verifier, qint64 ctrlId)
{
    const qint64 before = countOf(verifier, QStringLiteral("HTOPERATIONLOG"), QString());
    // 人机先把游标放到结果队列末尾，之后 scada 写的结论都读得到。
    arp::rtdb::QueueCursor cursor = front.cursorAtEnd(arp::rtdb::kQueueControlResult);
    // 人机带上操作人、监护人与操作票（五防结果填通过；放行暂不看它）。
    CommandValue select = makeCommand(ctrlId, 0, 1, 1.0, 1);
    select.wfResult = arp::rtdb::WfResultPassed;
    arp::rtdb::copyUtf8Field("操作员甲", select.operatorName, sizeof(select.operatorName));
    arp::rtdb::copyUtf8Field("监护人乙", select.supervisorName, sizeof(select.supervisorName));
    select.ticketId = 21;
    select.ticketItem = 4;
    select.requestId = arp::rtdb::newRequestId();
    CommandValue execute = select;
    execute.controlStep = 2;
    execute.requestId = arp::rtdb::newRequestId();
    expectStatus(front.writeCommand(select), kOk, "front: select command queued");

    // 前置取走选择，回执装置选择成功；人机读到选择成功的结论（带票号、项号）。
    CommandValue down = CommandValue();
    expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                   && front.popControlDown(&down) && down.controlStep == 1,
               "downlink carries the select step");
    expectStatus(front.writeControlResult(makeReceipt(ctrlId, 1, 0, 1700000009000LL)), kOk,
                 "front: select receipt queued");
    ControlResult outcome = ControlResult();
    expectTrue(nextOutcome(front, &cursor, ctrlId, 1, &outcome)
                   && outcome.resultCode == 0 && outcome.ticketId == 21
                   && outcome.ticketItem == 4 && reasonOf(outcome) == "选择成功"
                   && outcome.requestId == select.requestId,
               "client reads the select conclusion with the ticket and its request id");

    expectStatus(front.writeCommand(execute), kOk, "front: execute command queued");
    expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                   && front.popControlDown(&down) && down.controlStep == 2,
               "downlink carries the execute step");

    // 前置回执：设备执行成功。
    expectStatus(front.writeControlResult(makeReceipt(ctrlId, 2, 0, 1700000010000LL)), kOk,
                 "front: control result queued");
    expectTrue(nextOutcome(front, &cursor, ctrlId, 2, &outcome) && outcome.resultCode == 0
                   && outcome.ticketId == 21 && reasonOf(outcome) == "执行成功"
                   && outcome.requestId == execute.requestId,
               "client reads the execute conclusion with the execute request id");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                       QStringLiteral("CTRLSIGID = %1").arg(ctrlId))
               >= 3;
    }, kWaitMs), "operation rows written for select, execute and confirm");
    expectTrue(countOf(verifier, QStringLiteral("HTOPERATIONLOG"), QString()) > before,
               "operation table grew");
    // 选择、执行、前置回执三行都记命令里的操作人、监护人和操作票。
    const QString people = QStringLiteral(
        "CTRLSIGID = %1 AND OPERATORNAME = '操作员甲' AND SUPERVISORNAME = '监护人乙' "
        "AND OPERATIONMSG = '操作票 21 第 4 项'").arg(ctrlId);
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTOPERATIONLOG"), people) >= 3;
    }, kWaitMs), "select, execute and confirm rows carry the operator, supervisor and ticket");

    // 没选择就执行：scada 拒绝，人机立即读到拒绝的结论。
    expectStatus(front.writeCommand(execute), kOk, "front: execute without select queued");
    expectTrue(nextOutcome(front, &cursor, ctrlId, 2, &outcome) && outcome.resultCode == 1
                   && reasonOf(outcome) == "未选择",
               "client reads the refusal of an execute without select");

    // 装置拒绝选择：会话结束，记「装置拒绝选择」，人机读到拒绝；之后的执行按未选择拒绝。
    expectStatus(front.writeCommand(select), kOk, "front: second select queued");
    expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                   && front.popControlDown(&down),
               "second select sent down");
    expectStatus(front.writeControlResult(makeReceipt(ctrlId, 1, 1, 1700000011000LL)), kOk,
                 "front: device refuses the select");
    expectTrue(nextOutcome(front, &cursor, ctrlId, 1, &outcome) && outcome.resultCode == 1
                   && reasonOf(outcome) == "装置拒绝选择",
               "client reads the device refusal of the select");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                       QStringLiteral("CTRLSIGID = %1 AND OPERATIONRESULT = '装置拒绝选择'")
                           .arg(ctrlId))
               >= 1;
    }, kWaitMs), "device refusal of the select logged");
    expectEq(countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                     QStringLiteral("OPERATIONRESULT = '未执行'")),
             0, "select receipts and scada's own conclusions do not log 'not executed'");
}

// 设点：RTCONTROL 里 CONTROLTYPE=6（短浮点设点）的一行。超出范围的选择不下发；
// 选择、执行原样下发 CONTROLTYPE 与 SETTINGVALUE，前置回执后 HTOPERATIONLOG 记下设定值。
void scenarioSetpoint(RtdbMng &front, arp::db::Database *verifier, qint64 ctrlId)
{
    const auto setpointCmd = [ctrlId](double setting, qint64 step) {
        CommandValue cmd = makeCommand(ctrlId, 6, 1, setting, step);
        cmd.source = arp::rtdb::CommandSourceLocalHmi;
        arp::rtdb::copyUtf8Field("操作员甲", cmd.operatorName, sizeof(cmd.operatorName));
        arp::rtdb::copyUtf8Field("监护人乙", cmd.supervisorName, sizeof(cmd.supervisorName));
        return cmd;
    };
    const double value = 12.75;
    expectStatus(front.writeCommand(setpointCmd(1e39, 1)), kOk,
                 "front: out-of-range setpoint select queued");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                       QStringLiteral("CTRLSIGID = %1").arg(ctrlId))
               >= 1;
    }, kWaitMs), "out-of-range setpoint logged");
    expectEq(front.controlDownCount(), 0, "out-of-range setpoint is not sent down");
    expectStatus(front.writeCommand(setpointCmd(value, 1)), kOk,
                 "front: setpoint select queued");
    expectStatus(front.writeCommand(setpointCmd(value, 2)), kOk,
                 "front: setpoint execute queued");
    expectTrue(waitUntil([&]() { return front.controlDownCount() >= 2; }, kWaitMs),
               "downlink holds setpoint select and execute");
    CommandValue down = CommandValue();
    for (int step = 1; step <= 2; ++step) {
        expectTrue(front.popControlDown(&down), "front pops setpoint step");
        expectEq(down.controlStep, step, "setpoint downlink step");
        expectEq(down.CONTROLTYPE, 6, "setpoint downlink keeps CONTROLTYPE");
        expectTrue(down.SETTINGVALUE == value, "setpoint downlink keeps SETTINGVALUE");
    }
    expectStatus(front.writeControlResult(makeReceipt(ctrlId, 2, 0, 1700000030000LL)), kOk,
                 "front: setpoint result queued");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                       QStringLiteral("CTRLSIGID = %1 AND OPERVALUE = 12.75").arg(ctrlId))
               >= 3;
    }, kWaitMs), "setpoint select, execute and result logged with the value");
}

// 第 3 项：序号连续，HTLOCALID 与各表最大序号一致。
void scenarioSequences(arp::db::Database *verifier)
{
    QList<QStringList> cos;
    expectTrue(runQuery(verifier,
                        QStringLiteral("SELECT COUNT(*), MAX(LOCALID), COUNT(DISTINCT LOCALID) "
                                       "FROM HTCOSLOG"),
                        &cos),
               "query cos sequence");
    if (!cos.isEmpty()) {
        expectEq(cos.first()[0].toLongLong(), cos.first()[2].toLongLong(),
                 "cos LOCALID values are distinct");
    }
    QList<QStringList> seq;
    expectTrue(runQuery(verifier, QStringLiteral("SELECT COSID, OPERATIONID FROM HTLOCALID"),
                        &seq),
               "query HTLOCALID");
    if (!seq.isEmpty() && !cos.isEmpty()) {
        expectEq(seq.first()[0].toLongLong(), cos.first()[1].toLongLong(),
                 "HTLOCALID.COSID matches the largest cos LOCALID");
    }
}

// 第 4 项：库断开时事件留在内存缓冲，恢复后补写，序号连续，不丢。
void scenarioOutage(RtdbMng &front, arp::db::Database *verifier, qint64 yxId, const QString &iniPath)
{
    arp::db::Database blocker;
    QString error;
    expectTrue(blocker.loadFromIni(iniPath, &error) && blocker.open(&error),
               "outage: second connection opened");
    const qint64 before = countOf(verifier, QStringLiteral("HTCOSLOG"), QString());
    // 独占写锁：scada 的写入会失败，事件进内存缓冲。
    expectTrue(blocker.exec(QStringLiteral("BEGIN EXCLUSIVE"), &error),
               "outage: exclusive lock taken");
    expectStatus(front.writeYx(DigitalValue{yxId, 1.0, 0, 1700000020000LL, 0}), kOk,
                 "outage: yx change 1");
    expectStatus(front.writeYx(DigitalValue{yxId, 0.0, 0, 1700000021000LL, 0}), kOk,
                 "outage: yx change 0");
    expectStatus(front.writeYx(DigitalValue{yxId, 1.0, 0, 1700000022000LL, 0}), kOk,
                 "outage: yx change 1 again");
    QThread::msleep(2500);
    // 独占锁期间别的连接读不了库，用持锁的连接自己数：scada 一行也没写进去。
    expectEq(countOf(&blocker, QStringLiteral("HTCOSLOG"), QString()), before,
             "outage: no rows written while the database is locked");

    // 放开锁，缓冲里的事件应当补写完。
    expectTrue(blocker.exec(QStringLiteral("COMMIT"), &error), "outage: lock released");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTCOSLOG"), QString()) > before;
    }, kWaitMs), "outage: buffered events written after recovery");

    // 写库进程可能正在写，读取遇到短暂锁时重试。
    QList<QStringList> rows;
    QString queryError;
    const bool queried = waitUntil([&]() {
        RowSet set;
        const bool ok = verifier->query(QStringLiteral("SELECT COUNT(*), MIN(LOCALID), MAX(LOCALID), "
                                                       "COUNT(DISTINCT LOCALID) FROM HTCOSLOG"),
                                        onRow, &set, &queryError);
        rows = set.rows;
        return ok && !rows.isEmpty();
    }, kWaitMs);
    if (!queried) {
        std::fprintf(stderr, "%s: query error: %s\n", kProgramName,
                     queryError.toUtf8().constData());
    }
    expectTrue(queried, "outage: query sequence after recovery");
    if (!rows.isEmpty()) {
        const qint64 count = rows.first()[0].toLongLong();
        const qint64 first = rows.first()[1].toLongLong();
        const qint64 last = rows.first()[2].toLongLong();
        const qint64 distinctCount = rows.first()[3].toLongLong();
        expectEq(distinctCount, count, "outage: no duplicate LOCALID");
        expectEq(last - first + 1, count, "outage: LOCALID has no gap, no event lost");
    }
}

// 第 5 项：变位后遥信断面带未确认标志；人机写确认，scada 清标志并把 HTCOSLOG 行标为已确认。
void scenarioAck(RtdbMng &front, arp::db::Database *verifier, qint64 yxId)
{
    DigitalValue image{0, 0.0, 0, 0, 0};
    expectTrue(front.readYx(yxId, &image), "ack: yx image present");
    expectEq(image.unacked, 1, "change leaves the point unacknowledged");

    AckValue ack;
    std::memset(&ack, 0, sizeof(ack));
    ack.YXSIGNALID = yxId;
    ack.CURRENTTIMETAG = 1700000030000LL;
    std::strncpy(ack.ackPerson, "tester", sizeof(ack.ackPerson) - 1);
    expectStatus(front.writeAck(ack), kOk, "ack: confirmation queued");

    expectTrue(waitUntil([&]() {
        QList<QStringList> rows;
        return runQuery(verifier,
                        QStringLiteral("SELECT FLAGACK, ACKPERSON FROM HTCOSLOG WHERE YXID = %1 "
                                       "ORDER BY LOCALID DESC LIMIT 1")
                            .arg(yxId),
                        &rows)
               && !rows.isEmpty() && rows.first()[0] == QStringLiteral("1")
               && rows.first()[1] == QStringLiteral("tester");
    }, kWaitMs), "last change row is acknowledged by tester");
    expectTrue(waitUntil([&]() {
        DigitalValue now{0, 0.0, 0, 0, 0};
        return front.readYx(yxId, &now) && now.unacked == 0;
    }, kWaitMs), "unacked flag is cleared on the image");
}

// 启动 arp_scada，等它打印 ARP_READY。进程对象可以重复使用。
bool startScada(QProcess *scada, const Paths &paths, const QString &iniPath,
                const QString &instance, const QStringList &extra = QStringList())
{
    scada->setProcessChannelMode(QProcess::MergedChannels);
    arp::core::prepareGracefulStop(scada);
    QString scadaProg;
    QStringList scadaArgs;
    arp::core::resolveServiceLaunch(paths.scada,
                                    QStringList() << QStringLiteral("--instance") << instance
                                                  << QStringLiteral("--db-config") << iniPath
                                                  << extra,
                                    &scadaProg, &scadaArgs);
    scada->start(scadaProg, scadaArgs);
    QByteArray output;
    return scada->waitForStarted(kStartTimeoutMs)
           && waitForToken(scada, QByteArrayLiteral("ARP_READY"), &output, kStartTimeoutMs);
}

// 换配置后重启 scada：先请它正常退出（Windows 上发 CTRL_BREAK，无控制台时立即转强制结束，不白等 5 秒），
// 确认旧进程不在了才起新的，避免两个 scada 抢命令队列。
bool restartScada(QProcess *scada, const Paths &paths, const QString &iniPath,
                  const QString &instance)
{
    if (!arp::core::requestGracefulStop(scada) || !scada->waitForFinished(5000)) {
        scada->kill();
        scada->waitForFinished(5000);
    }
    return scada->state() == QProcess::NotRunning && startScada(scada, paths, iniPath, instance);
}

// scada 重启后从断面接着走（不从库里 RTANALOG、RTDIGITAL 存的旧值起算）：遥测还在越限中，重启后同一越限
// 区间的新值不再出越限记录；遥信的变位还没确认，重启后再刷新这个遥信，断面上的未确认标志不被清掉。
void scenarioRestartKeepsState(RtdbMng &front, arp::db::Database *verifier, QProcess *scada,
                               const Paths &paths, const QString &iniPath, const QString &instance,
                               qint64 yxId, qint64 ycId, double limit)
{
    AnalogValue analog{0, 0.0, 0, 0, 0};
    DigitalValue digital{0, 0.0, 0, 0, 0};
    expectTrue(front.readYc(ycId, &analog) && analog.BREAKLIMIT != 0,
               "restart: analog is over its limit before the restart");
    expectTrue(front.readYx(yxId, &digital) && digital.unacked == 1,
               "restart: yx change is unacknowledged before the restart");
    const QString limitWhere = QStringLiteral("SIGNALID = %1").arg(ycId);
    const qint64 limitsBefore = countOf(verifier, QStringLiteral("HTBREAKLIMITLOG"), limitWhere);
    const qint64 cosBefore =
        countOf(verifier, QStringLiteral("HTCOSLOG"), QStringLiteral("YXID = %1").arg(yxId));

    expectTrue(restartScada(scada, paths, iniPath, instance), "restart: scada restarted");
    expectStatus(front.writeYc(AnalogValue{ycId, limit + 10.5, 0, 1700000040000LL, 0}), kOk,
                 "restart: analog still over the limit");
    expectStatus(front.writeYx(DigitalValue{yxId, digital.REALVALUE, 0, 1700000041000LL, 0}), kOk,
                 "restart: yx refreshed with the same value");
    expectTrue(waitUntil([&]() { return front.ycCount() == 0 && front.yxCount() == 0; }, kWaitMs),
               "restart: scada took the refreshed values");
    // 事件先进 scada 的待写队列，每轮写库；等两轮以上再数。
    QThread::msleep(1000);
    expectEq(countOf(verifier, QStringLiteral("HTBREAKLIMITLOG"), limitWhere), limitsBefore,
             "restart: no repeated limit record for the same violation");
    expectEq(countOf(verifier, QStringLiteral("HTCOSLOG"), QStringLiteral("YXID = %1").arg(yxId)),
             cosBefore, "restart: refreshing an unchanged yx records no change");
    expectTrue(front.readYc(ycId, &analog) && analog.BREAKLIMIT != 0,
               "restart: analog image keeps its limit state");
    expectTrue(front.readYx(yxId, &digital) && digital.unacked == 1,
               "restart: yx image stays unacknowledged");
    // 重启后头一次真实的变位照常记（运行库从断面接值时按「见过」处理，不把它当初值吞掉）。
    expectStatus(front.writeYx(DigitalValue{yxId, digital.REALVALUE > 0.5 ? 0.0 : 1.0, 0,
                                            1700000042000LL, 0}),
                 kOk, "restart: real change after the restart");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTCOSLOG"), QStringLiteral("YXID = %1").arg(yxId))
               > cosBefore;
    }, kWaitMs), "restart: the first real change after the restart is recorded");
}

// 后台全部重启过（段是新建的）时断面上没有未确认标志：scada 启动时按库里还没确认的变位记录补回来。
// 这里把断面上的标志清掉来模拟新段，再重启 scada。
void scenarioUnackedFromDatabase(RtdbMng &front, arp::db::Database *verifier, QProcess *scada,
                                 const Paths &paths, const QString &iniPath,
                                 const QString &instance, qint64 yxId)
{
    expectTrue(countOf(verifier, QStringLiteral("HTCOSLOG"),
                       QStringLiteral("YXID = %1 AND FLAGACK = 0").arg(yxId)) > 0,
               "unacked: the database has unacknowledged changes of the yx");
    DigitalValue image{0, 0.0, 0, 0, 0};
    expectTrue(front.readYx(yxId, &image), "unacked: yx image present");
    image.unacked = 0;
    expectStatus(front.updateYxImage(image), kOk, "unacked: flag cleared as on a new segment");
    expectTrue(restartScada(scada, paths, iniPath, instance), "unacked: scada restarted");
    expectTrue(front.readYx(yxId, &image) && image.unacked == 1,
               "unacked: flag restored from the unacknowledged rows");
}

// 第 6 项：进程被强制结束时，未写入库的事件已落地到本机文件；再启动时先补写，不丢。
// 遥脉：前置 writeYm 写 300 条累计量（多于缺省 256 的队列深度），scada 取空遥脉队列，
// 前置才能一直写进去；断面是最后一条，队列最后为空。
void scenarioPower(RtdbMng &front)
{
    const int total = 300;
    int written = 0;
    QElapsedTimer clock;
    clock.start();
    while (written < total && clock.elapsed() < kWaitMs) {
        PowerValue power;
        power.YMSIGNALID = 7;
        power.REALVALUE = 1000.0 + written;
        power.STATUS = 0;
        power.CURRENTTIMETAG = 1700000100000LL + written;
        const WriteStatus status = front.writeYm(power);
        if (status == kOk) {
            written += 1;
        } else if (status == arp::rtdb::kQueueFull) {
            QThread::msleep(5);
        } else {
            break;
        }
    }
    expectEq(written, total, "front wrote every counter while scada drained the queue");
    expectTrue(waitUntil([&]() { return front.ymCount() == 0; }, kWaitMs),
               "scada drained the counter queue");
    PowerValue image;
    expectTrue(front.readPower(7, &image) && image.REALVALUE == 1000.0 + total - 1,
               "counter image holds the last value");
}

void scenarioSpool(RtdbMng &front, arp::db::Database *verifier, QProcess *scada, const Paths &paths,
                   const QString &iniPath, const QString &instance, const QString &spoolPath,
                   qint64 yxId)
{
    const qint64 before = countOf(verifier, QStringLiteral("HTCOSLOG"), QString());
    arp::db::Database blocker;
    QString error;
    expectTrue(blocker.loadFromIni(iniPath, &error) && blocker.open(&error),
               "spool: second connection opened");
    expectTrue(blocker.exec(QStringLiteral("BEGIN EXCLUSIVE"), &error),
               "spool: exclusive lock taken");
    expectStatus(front.writeYx(DigitalValue{yxId, 0.0, 0, 1700000040000LL, 0}), kOk,
                 "spool: yx change 0");
    expectStatus(front.writeYx(DigitalValue{yxId, 1.0, 0, 1700000041000LL, 0}), kOk,
                 "spool: yx change 1");
    expectTrue(waitUntil([&]() { return QFile::exists(spoolPath); }, kWaitMs),
               "spool: buffered events reached the local file");

    // 强制结束：不跑收尾，缓冲只剩落地文件。
    scada->kill();
    scada->waitForFinished(5000);
    expectTrue(blocker.exec(QStringLiteral("COMMIT"), &error), "spool: lock released");
    expectTrue(startScada(scada, paths, iniPath, instance), "spool: scada restarted");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTCOSLOG"), QString()) > before;
    }, kWaitMs), "spool: buffered events replayed after restart");
    expectTrue(waitUntil([&]() { return !QFile::exists(spoolPath); }, kWaitMs),
               "spool: file removed once replayed");

    QList<QStringList> rows;
    const bool queried = waitUntil([&]() {
        RowSet set;
        QString queryError;
        const bool ok = verifier->query(QStringLiteral("SELECT COUNT(*), MIN(LOCALID), "
                                                       "MAX(LOCALID), COUNT(DISTINCT LOCALID) "
                                                       "FROM HTCOSLOG"),
                                        onRow, &set, &queryError);
        rows = set.rows;
        return ok && !rows.isEmpty();
    }, kWaitMs);
    expectTrue(queried, "spool: sequence readable after replay");
    if (queried) {
        const qint64 count = rows.first()[0].toLongLong();
        const qint64 first = rows.first()[1].toLongLong();
        const qint64 last = rows.first()[2].toLongLong();
        expectEq(rows.first()[3].toLongLong(), count, "spool: no duplicate LOCALID after replay");
        expectEq(last - first + 1, count, "spool: LOCALID has no gap after replay");
    }
    blocker.close();
}

// 崩溃恢复去重与告警风暴：
//   1. 模拟进程在事务提交成功、删除落地文件前被强杀：落地文件里既有库里已有的 LOCALID，也有未写入的新行；
//      重启后跳过已提交行不撞主键卡死，补写新行并清理落地文件。
//   2. 连续写入 400 次遥信变位，成批事务入库在时限内全部落库且 LOCALID 连续无重复。
void scenarioSpoolDedupAndStorm(RtdbMng &front, arp::db::Database *verifier, QProcess *scada,
                                const Paths &paths, const QString &iniPath,
                                const QString &instance, const QString &spoolPath, qint64 yxId)
{
    QList<QStringList> maxRows;
    expectTrue(runQuery(verifier, QStringLiteral("SELECT MAX(LOCALID) FROM HTCOSLOG"), &maxRows)
                   && !maxRows.isEmpty(),
               "dedup: read current max COS LOCALID");
    const qint64 existingMax = maxRows.isEmpty() ? 0 : maxRows.first().first().toLongLong();
    const qint64 freshId = existingMax + 1;

    scada->kill();
    scada->waitForFinished(5000);

    // 构造包含一条已提交行（existingMax）与一条未提交行（freshId）的落地文件（与 ScadaEventStore 格式一致）。
    const QString insertSql = QStringLiteral(
        "INSERT INTO HTCOSLOG (LOCALID, REMOTEID, YXID, YXNAME, OLDVALUE, NEWVALUE, STARTTIME, "
        "MSEC, SITEID, BAYID, EQUIPID, FLAGACK) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
    const int kIntKind = static_cast<int>(arp::DbParam::Integer);
    const int kTextKind = static_cast<int>(arp::DbParam::Text);
    const auto makeCosStmt = [&insertSql, yxId, kIntKind, kTextKind](qint64 localId) {
        const QString json = QStringLiteral(
            "{\"sql\":\"%1\",\"params\":["
            "{\"k\":%2,\"d\":\"\",\"i\":\"%4\",\"r\":\"0\"},"
            "{\"k\":%2,\"d\":\"\",\"i\":\"0\",\"r\":\"0\"},"
            "{\"k\":%2,\"d\":\"\",\"i\":\"%5\",\"r\":\"0\"},"
            "{\"k\":%3,\"d\":\"ZGVkdXA=\",\"i\":\"0\",\"r\":\"0\"},"
            "{\"k\":%2,\"d\":\"\",\"i\":\"0\",\"r\":\"0\"},"
            "{\"k\":%2,\"d\":\"\",\"i\":\"1\",\"r\":\"0\"},"
            "{\"k\":%3,\"d\":\"MjAyNi0xMS0xNyAwMDowMDowMC4wMDA=\",\"i\":\"0\",\"r\":\"0\"},"
            "{\"k\":%2,\"d\":\"\",\"i\":\"0\",\"r\":\"0\"},"
            "{\"k\":%2,\"d\":\"\",\"i\":\"1\",\"r\":\"0\"},"
            "{\"k\":%2,\"d\":\"\",\"i\":\"1\",\"r\":\"0\"},"
            "{\"k\":%2,\"d\":\"\",\"i\":\"1\",\"r\":\"0\"},"
            "{\"k\":%2,\"d\":\"\",\"i\":\"0\",\"r\":\"0\"}"
            "]}")
            .arg(insertSql)
            .arg(kIntKind)
            .arg(kTextKind)
            .arg(localId)
            .arg(yxId);
        return json;
    };
    const QString spoolJson = QStringLiteral(
        "{\"sequences\":{\"cos\":\"%1\",\"soe\":\"0\",\"limit\":\"0\",\"oper\":\"0\"},"
        "\"statements\":[%2,%3]}")
        .arg(freshId)
        .arg(makeCosStmt(existingMax), makeCosStmt(freshId));
    QFile spoolFile(spoolPath);
    expectTrue(spoolFile.open(QIODevice::WriteOnly | QIODevice::Truncate),
               "dedup: wrote synthetic crash spool file");
    spoolFile.write(spoolJson.toUtf8());
    spoolFile.close();

    expectTrue(startScada(scada, paths, iniPath, instance),
               "dedup: scada restarted with duplicate+fresh spool");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTCOSLOG"),
                       QStringLiteral("LOCALID = %1").arg(freshId)) == 1;
    }, kWaitMs), "dedup: fresh spooled row replayed without stalling on duplicate LOCALID");
    expectTrue(waitUntil([&]() { return !QFile::exists(spoolPath); }, kWaitMs),
               "dedup: spool file cleared after deduplicated replay");

    // 告警风暴：400 次变位成批事务入库。
    const qint64 stormBefore = countOf(verifier, QStringLiteral("HTCOSLOG"), QString());
    DigitalValue current{0, 0.0, 0, 0, 0};
    expectTrue(front.readYx(yxId, &current), "storm: read current yx image");
    double nextVal = current.REALVALUE > 0.5 ? 0.0 : 1.0;
    const int kStormCount = 400;
    int sent = 0;
    QElapsedTimer stormClock;
    stormClock.start();
    while (sent < kStormCount && stormClock.elapsed() < kWaitMs) {
        const WriteStatus st = front.writeYx(
            DigitalValue{yxId, nextVal, 0, 1700000150000LL + sent * 10LL, 0});
        if (st == kOk) {
            nextVal = nextVal > 0.5 ? 0.0 : 1.0;
            sent += 1;
        } else if (st == arp::rtdb::kQueueFull) {
            QThread::msleep(2);
        } else {
            break;
        }
    }
    expectEq(sent, kStormCount, "storm: all 400 yx changes enqueued");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTCOSLOG"), QString())
               >= stormBefore + kStormCount;
    }, kWaitMs), "storm: all 400 changes flushed to database in batched transactions");
    const qint64 stormMs = stormClock.elapsed();
    std::printf("%s: alarm storm %d COS rows flushed in %lld ms\n",
                kProgramName, kStormCount, static_cast<long long>(stormMs));
    std::fflush(stdout);
    QList<QStringList> checkRows;
    expectTrue(runQuery(verifier,
                        QStringLiteral("SELECT COUNT(*), MIN(LOCALID), MAX(LOCALID), "
                                       "COUNT(DISTINCT LOCALID) FROM HTCOSLOG"),
                        &checkRows)
                   && !checkRows.isEmpty(),
               "storm: query COS sequence integrity");
    if (!checkRows.isEmpty()) {
        const qint64 count = checkRows.first()[0].toLongLong();
        const qint64 first = checkRows.first()[1].toLongLong();
        const qint64 last = checkRows.first()[2].toLongLong();
        expectEq(checkRows.first()[3].toLongLong(), count, "storm: no duplicate LOCALID");
        expectEq(last - first + 1, count, "storm: LOCALID contiguous");
    }

    // SOE 突发风暴：连续写入 200 条 SOE，通过 popSoeBatch 成批消费并成批事务入库，LOCALID 与 HTLOCALID 一致。
    const qint64 soeBefore = countOf(verifier, QStringLiteral("HTSOELOG"), QString());
    const int kSoeStorm = 200;
    int soeSent = 0;
    QElapsedTimer soeClock;
    soeClock.start();
    while (soeSent < kSoeStorm && soeClock.elapsed() < kWaitMs) {
        const WriteStatus st = front.writeSoe(
            SoeValue{yxId, (soeSent % 2) ? 1.0 : 0.0, 0, 1700000180000LL + soeSent * 5LL});
        if (st == kOk) {
            soeSent += 1;
        } else if (st == arp::rtdb::kQueueFull) {
            QThread::msleep(2);
        } else {
            break;
        }
    }
    expectEq(soeSent, kSoeStorm, "storm: all 200 soe entries enqueued");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTSOELOG"), QString()) >= soeBefore + kSoeStorm;
    }, kWaitMs), "storm: all 200 soe entries flushed to database");
    QList<QStringList> soeSeq;
    QList<QStringList> localSeq;
    expectTrue(runQuery(verifier,
                        QStringLiteral("SELECT COUNT(*), MIN(LOCALID), MAX(LOCALID), "
                                       "COUNT(DISTINCT LOCALID) FROM HTSOELOG"),
                        &soeSeq)
                   && !soeSeq.isEmpty(),
               "storm: query SOE sequence integrity");
    expectTrue(runQuery(verifier, QStringLiteral("SELECT COSID, SOEID FROM HTLOCALID"), &localSeq)
                   && !localSeq.isEmpty(),
               "storm: query HTLOCALID after COS+SOE storm");
    if (!soeSeq.isEmpty() && !localSeq.isEmpty()) {
        const qint64 sc = soeSeq.first()[0].toLongLong();
        const qint64 sfirst = soeSeq.first()[1].toLongLong();
        const qint64 slast = soeSeq.first()[2].toLongLong();
        expectEq(soeSeq.first()[3].toLongLong(), sc, "storm: no duplicate SOE LOCALID");
        expectEq(slast - sfirst + 1, sc, "storm: SOE LOCALID contiguous");
        expectEq(localSeq.first()[1].toLongLong(), slast,
                 "storm: HTLOCALID.SOEID matches MAX(HTSOELOG.LOCALID)");
    }
}

QString utf8Text(const char *text)
{
    return QString::fromUtf8(text);
}

// 人机下发一条人工命令。操作人是 UTF-8。
bool sendManual(RtdbMng &front, int action, int pointType, qint64 pointId, double value)
{
    arp::rtdb::ManualCommand command;
    std::memset(&command, 0, sizeof(command));
    command.action = action;
    command.pointType = pointType;
    command.pointId = pointId;
    command.value = value;
    command.CURRENTTIMETAG = 0;
    std::strncpy(command.operatorName, "测试员", sizeof(command.operatorName) - 1);
    return front.writeManual(command) == kOk;
}

bool analogIs(RtdbMng &front, qint64 id, double value, qint64 status, int state)
{
    AnalogValue image{0, 0.0, 0, 0, 0};
    return front.readYc(id, &image) && image.REALVALUE == value && image.STATUS == status
        && front.manualState(arp::rtdb::ManualPointAnalog, id) == state;
}

qint64 manualRows(arp::db::Database *verifier)
{
    return countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                   QStringLiteral("CTRLTYPE >= 101 AND CTRLTYPE <= 103"));
}

// 第 7 项：人工置数与封锁（缺省本机配置：不出告警、重启后保持）。
void scenarioManual(RtdbMng &front, arp::db::Database *verifier, qint64 yxId, qint64 ycId,
                    double limit, const QString &manualPath)
{
    const qint64 rowsBefore = manualRows(verifier);
    expectStatus(front.writeYc(AnalogValue{ycId, 10.0, 0, 1700000200000LL, 0}), kOk,
                 "manual: field value 10");
    expectTrue(waitUntil([&]() { return analogIs(front, ycId, 10.0, 0, 0); }, kWaitMs),
               "manual: field value on the image");
    const QString limitWhere = QStringLiteral("SIGNALID = %1").arg(ycId);
    const qint64 limitsBefore = countOf(verifier, QStringLiteral("HTBREAKLIMITLOG"), limitWhere);

    // 置数越限值：断面是人工值、品质 Substituted，缺省不出越限告警。
    const double manualValue = limit + 20.0;
    expectTrue(sendManual(front, arp::rtdb::ManualActionSet, arp::rtdb::ManualPointAnalog, ycId,
                          manualValue),
               "manual: set queued");
    expectTrue(waitUntil([&]() {
        return analogIs(front, ycId, manualValue, 0x20, arp::rtdb::ManualStateSet);
    }, kWaitMs), "manual: image holds the manual value with Substituted");
    expectStatus(front.writeYc(AnalogValue{ycId, 11.0, 0, 1700000201000LL, 0}), kOk,
                 "manual: field value 11 while set");
    expectStatus(front.writeYc(AnalogValue{ycId, 12.0, 0, 1700000202000LL, 0}), kOk,
                 "manual: field value 12 while set");
    expectTrue(waitUntil([&]() { return front.ycCount() == 0; }, kWaitMs),
               "manual: scada drained the field values");
    expectTrue(analogIs(front, ycId, manualValue, 0x20, arp::rtdb::ManualStateSet),
               "manual: field values do not overwrite the manual value");
    expectTrue(waitUntil([&]() { return manualRows(verifier) >= rowsBefore + 1; }, kWaitMs),
               "manual: set logged");
    expectEq(countOf(verifier, QStringLiteral("HTBREAKLIMITLOG"), limitWhere), limitsBefore,
             "manual: no limit alarm for the manual value by default");
    std::vector<std::int64_t> ids;
    std::vector<int> states;
    front.readManualPoints(arp::rtdb::ManualPointAnalog, &ids, &states);
    expectTrue(ids.size() == 1 && ids[0] == ycId, "manual: the point is listed as set");
    QFile record(manualPath);
    expectTrue(record.open(QIODevice::ReadOnly)
                   && record.readAll().contains(QByteArray::number(ycId)),
               "manual: local record lists the point");
    record.close();

    // 取消：恢复最近现场值 12，品质正常。
    expectTrue(sendManual(front, arp::rtdb::ManualActionCancel, arp::rtdb::ManualPointAnalog,
                          ycId, 0.0),
               "manual: cancel queued");
    expectTrue(waitUntil([&]() { return analogIs(front, ycId, 12.0, 0, 0); }, kWaitMs),
               "manual: cancel restores the latest field value");
    expectTrue(waitUntil([&]() { return !QFile::exists(manualPath); }, kWaitMs),
               "manual: local record removed when nothing is set");

    // 拒绝：没有置数的点取消；点表里没有的点置数。
    expectTrue(sendManual(front, arp::rtdb::ManualActionCancel, arp::rtdb::ManualPointAnalog,
                          ycId, 0.0),
               "manual: second cancel queued");
    expectTrue(sendManual(front, arp::rtdb::ManualActionSet, arp::rtdb::ManualPointAnalog,
                          987654, 1.0),
               "manual: unknown point queued");

    // 遥信封锁：冻结、加 Blocked；封锁期间的变位不出 COS；解除后恢复并出 COS。
    expectStatus(front.writeYx(DigitalValue{yxId, 1.0, 0, 1700000210000LL, 0}), kOk,
                 "manual: yx field 1");
    expectTrue(waitUntil([&]() {
        DigitalValue image{0, 0.0, 0, 0, 0};
        return front.readYx(yxId, &image) && image.REALVALUE == 1.0 && front.yxCount() == 0;
    }, kWaitMs), "manual: yx field on the image");
    const QString cosWhere = QStringLiteral("YXID = %1").arg(yxId);
    expectTrue(waitUntil([&]() { return countOf(verifier, QStringLiteral("HTCOSLOG"), cosWhere) > 0; },
                         kWaitMs), "manual: cos rows readable");
    const qint64 cosBefore = countOf(verifier, QStringLiteral("HTCOSLOG"), cosWhere);
    expectTrue(sendManual(front, arp::rtdb::ManualActionBlock, arp::rtdb::ManualPointDigital,
                          yxId, 0.0),
               "manual: block queued");
    expectTrue(waitUntil([&]() {
        DigitalValue image{0, 0.0, 0, 0, 0};
        return front.readYx(yxId, &image) && (image.STATUS & 0x10) != 0
            && front.manualState(arp::rtdb::ManualPointDigital, yxId)
                   == arp::rtdb::ManualStateBlocked;
    }, kWaitMs), "manual: digital blocked");
    expectStatus(front.writeYx(DigitalValue{yxId, 0.0, 0, 1700000211000LL, 0}), kOk,
                 "manual: yx field 0 while blocked");
    expectTrue(waitUntil([&]() { return front.yxCount() == 0; }, kWaitMs),
               "manual: scada drained the blocked field value");
    DigitalValue frozen{0, 0.0, 0, 0, 0};
    expectTrue(front.readYx(yxId, &frozen) && frozen.REALVALUE == 1.0,
               "manual: blocked digital stays frozen");
    expectTrue(sendManual(front, arp::rtdb::ManualActionUnblock, arp::rtdb::ManualPointDigital,
                          yxId, 0.0),
               "manual: unblock queued");
    expectTrue(waitUntil([&]() {
        DigitalValue image{0, 0.0, 0, 0, 0};
        return front.readYx(yxId, &image) && image.REALVALUE == 0.0 && (image.STATUS & 0x10) == 0
            && front.manualState(arp::rtdb::ManualPointDigital, yxId) == 0;
    }, kWaitMs), "manual: unblock restores the latest field value");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTCOSLOG"), cosWhere) == cosBefore + 1;
    }, kWaitMs), "manual: the change during the block is reported after unblock");

    // HTOPERATIONLOG：六条（置数、取消、两条拒绝、封锁、解除）。
    QList<QStringList> rows;
    expectTrue(waitUntil([&]() { return manualRows(verifier) >= rowsBefore + 6; }, kWaitMs),
               "manual: six operations logged");
    expectTrue(runQuery(verifier,
                        QStringLiteral("SELECT CTRLTYPE, OPERTYPE, OPERVALUE, OPERATORNAME, "
                                       "OPERATIONMSG, OPERATIONRESULT, CTRLSIGID FROM HTOPERATIONLOG "
                                       "WHERE CTRLTYPE >= 101 AND CTRLTYPE <= 103 ORDER BY LOCALID"),
                        &rows),
               "manual: operation rows readable");
    if (rows.size() >= rowsBefore + 6) {
        const QList<QStringList> tail = rows.mid(static_cast<int>(rowsBefore));
        expectTrue(tail[0][0] == QLatin1String("101") && tail[0][1] == QLatin1String("1")
                       && tail[0][2].toDouble() == manualValue
                       && tail[0][3] == utf8Text("测试员")
                       && tail[0][4] == utf8Text("旧值 10")
                       && tail[0][5] == utf8Text("成功"),
                   "manual: set row");
        expectTrue(tail[1][1] == QLatin1String("2") && tail[1][2].toDouble() == 12.0
                       && tail[1][5] == utf8Text("成功"),
                   "manual: cancel row");
        expectTrue(tail[2][5] == utf8Text("点没有置数"), "manual: rejected cancel row");
        expectTrue(tail[3][5] == utf8Text("信号不存在") && tail[3][6] == QLatin1String("987654"),
                   "manual: unknown point row");
        expectTrue(tail[4][0] == QLatin1String("102") && tail[4][1] == QLatin1String("3")
                       && tail[4][4] == utf8Text("旧值 1") && tail[4][5] == utf8Text("成功"),
                   "manual: block row");
        expectTrue(tail[5][1] == QLatin1String("4") && tail[5][2].toDouble() == 0.0,
                   "manual: unblock row");
    }
}

// 第 7 项（续）：重启与本机配置。scada 被强制结束后再起，置数保持（缺省），
// 期间的现场值在取消时恢复；keep=false 时重启后自动取消并记一条；
// alarm=true 时置数越限出告警，事件名带置数标记。
void scenarioManualRestart(RtdbMng &front, arp::db::Database *verifier, QProcess *scada,
                           const Paths &paths, const QString &iniPath, const QString &instance,
                           const QString &manualPath, qint64 ycId, double limit)
{
    expectTrue(sendManual(front, arp::rtdb::ManualActionSet, arp::rtdb::ManualPointAnalog, ycId,
                          33.0),
               "restart: set queued");
    expectTrue(waitUntil([&]() {
        return analogIs(front, ycId, 33.0, 0x20, arp::rtdb::ManualStateSet)
            && QFile::exists(manualPath);
    }, kWaitMs), "restart: set applied and recorded");
    scada->kill();
    scada->waitForFinished(5000);
    // scada 不在时现场照常送值：实时库不让它改断面，留在队列里。
    expectStatus(front.writeYc(AnalogValue{ycId, 13.0, 0, 1700000220000LL, 0}), kOk,
                 "restart: field value while scada is down");
    expectTrue(analogIs(front, ycId, 33.0, 0x20, arp::rtdb::ManualStateSet),
               "restart: image keeps the manual value while scada is down");
    expectTrue(startScada(scada, paths, iniPath, instance), "restart: scada restarted");
    expectTrue(waitUntil([&]() { return front.ycCount() == 0; }, kWaitMs),
               "restart: queued field value consumed");
    expectTrue(analogIs(front, ycId, 33.0, 0x20, arp::rtdb::ManualStateSet),
               "restart: manual value kept after the restart");
    expectTrue(sendManual(front, arp::rtdb::ManualActionCancel, arp::rtdb::ManualPointAnalog,
                          ycId, 0.0),
               "restart: cancel queued");
    expectTrue(waitUntil([&]() { return analogIs(front, ycId, 13.0, 0, 0); }, kWaitMs),
               "restart: cancel restores the field value received while scada was down");

    // 本机配置：重启后不保持、置数出告警。
    const QString localIni = QFileInfo(iniPath).absolutePath() + QStringLiteral("/local.ini");
    QFile local(localIni);
    expectTrue(local.open(QIODevice::WriteOnly | QIODevice::Text), "restart: local config written");
    local.write("[manual]\nalarm=true\nkeep=false\n");
    local.close();
    expectTrue(sendManual(front, arp::rtdb::ManualActionSet, arp::rtdb::ManualPointAnalog, ycId,
                          44.0),
               "restart: second set queued");
    expectTrue(waitUntil([&]() {
        return analogIs(front, ycId, 44.0, 0x20, arp::rtdb::ManualStateSet)
            && QFile::exists(manualPath);
    }, kWaitMs), "restart: second set applied");
    const QString autoCancel = QStringLiteral("CTRLTYPE = 101 AND OPERATIONRESULT = '%1'")
                                   .arg(utf8Text("重启后取消"));
    scada->kill();
    scada->waitForFinished(5000);
    expectTrue(startScada(scada, paths, iniPath, instance,
                          QStringList() << QStringLiteral("--local-config") << localIni),
               "restart: scada restarted with keep=false and alarm=true");
    expectTrue(waitUntil([&]() { return analogIs(front, ycId, 13.0, 0, 0); }, kWaitMs),
               "restart: keep=false releases the set point on start");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTOPERATIONLOG"), autoCancel) == 1;
    }, kWaitMs), "restart: the automatic cancel is logged");

    const QString markedLimit = QStringLiteral("SIGNALID = %1 AND SIGNALNAME LIKE '%2%'")
                                    .arg(ycId)
                                    .arg(utf8Text("【置数】"));
    expectTrue(sendManual(front, arp::rtdb::ManualActionSet, arp::rtdb::ManualPointAnalog, ycId,
                          limit + 30.0),
               "restart: over-limit set queued");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTBREAKLIMITLOG"), markedLimit) >= 1;
    }, kWaitMs), "restart: alarm=true raises a marked limit alarm for the manual value");
    expectTrue(sendManual(front, arp::rtdb::ManualActionCancel, arp::rtdb::ManualPointAnalog,
                          ycId, 0.0),
               "restart: final cancel queued");
    expectTrue(waitUntil([&]() { return analogIs(front, ycId, 13.0, 0, 0); }, kWaitMs),
               "restart: final cancel restores the field value");
}

// 第 8 项：节点角色（主备节点写在段头里，这里由本进程扮演）。
void scenarioRole(RtdbMng &front, arp::db::Database *verifier, qint64 yxId, qint64 ctrlId)
{
    const QString cosWhere = QStringLiteral("YXID = %1").arg(yxId);
    expectTrue(waitUntil([&]() { return front.yxCount() == 0; }, kWaitMs), "role: queue idle");
    // 先在主机态发起一次遥控选择，随后降备再升主：旧会话必须已在降备时清空，直接执行应被拒。
    expectStatus(front.setNodeRole(arp::rtdb::NodeRoleMaster), kOk, "role: master set before select");
    QThread::msleep(150);
    CommandValue down = CommandValue();
    while (front.popControlDown(&down)) {
    }
    CommandValue selectCmd = makeCommand(ctrlId, 0, 1, 1.0, 1);
    selectCmd.source = arp::rtdb::CommandSourceLocalHmi;
    arp::rtdb::copyUtf8Field("操作员甲", selectCmd.operatorName, sizeof(selectCmd.operatorName));
    arp::rtdb::copyUtf8Field("监护人乙", selectCmd.supervisorName, sizeof(selectCmd.supervisorName));
    selectCmd.requestId = arp::rtdb::newRequestId();
    expectStatus(front.writeCommand(selectCmd), kOk, "role: select queued before demotion");
    expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                   && front.popControlDown(&down) && down.CTRLSIGNALID == ctrlId
                   && down.controlStep == 1,
               "role: select sent down while master");
    DigitalValue image{0, 0.0, 0, 0, 0};
    expectTrue(front.readYx(yxId, &image), "role: yx image present");
    const double current = image.REALVALUE;
    const qint64 cosBefore = countOf(verifier, QStringLiteral("HTCOSLOG"), cosWhere);
    expectStatus(front.setNodeRole(arp::rtdb::NodeRoleStandby), kOk, "role: standby set");
    QThread::msleep(200);
    // 备机期间前置照常写：scada 只取空队列，不出事件。
    expectStatus(front.writeYx(DigitalValue{yxId, current == 0.0 ? 1.0 : 0.0, 0,
                                            1700000300000LL, 0}),
                 kOk, "role: change while standby");
    expectTrue(waitUntil([&]() { return front.yxCount() == 0; }, kWaitMs),
               "role: standby drains the queue");
    QThread::msleep(300);
    expectEq(countOf(verifier, QStringLiteral("HTCOSLOG"), cosWhere), cosBefore,
             "role: no change-of-state rows while standby");
    // 主机同步过来的断面：这里直接写回原值（备机期间前置写进来的值不算）。
    image.REALVALUE = current;
    expectStatus(front.updateYxImage(image), kOk, "role: image as the master had it");
    expectStatus(front.setNodeRole(arp::rtdb::NodeRoleMaster), kOk, "role: master set");
    QThread::msleep(200);
    // 降备前遗留的遥控选择会话已清空：重新升主后直接发执行应返回 NotSelected 且不下发。
    arp::rtdb::QueueCursor resultCursor = front.cursorAtEnd(arp::rtdb::kQueueControlResult);
    CommandValue execCmd = makeCommand(ctrlId, 0, 1, 1.0, 2);
    execCmd.source = arp::rtdb::CommandSourceLocalHmi;
    arp::rtdb::copyUtf8Field("操作员甲", execCmd.operatorName, sizeof(execCmd.operatorName));
    arp::rtdb::copyUtf8Field("监护人乙", execCmd.supervisorName, sizeof(execCmd.supervisorName));
    execCmd.requestId = arp::rtdb::newRequestId();
    expectStatus(front.writeCommand(execCmd), kOk, "role: stale execute queued after re-promotion");
    bool staleRejected = false;
    expectTrue(waitUntil([&]() {
        std::vector<ControlResult> results;
        std::uint64_t lost = 0;
        front.readControlResultSince(&resultCursor, &results, 16, &lost);
        for (const ControlResult &r : results) {
            // ScadaProcess::publishLog 把非超时拒收映射为 Rejected(1)，并在 reason 中写「未选择」。
            const QString reason = QString::fromUtf8(
                arp::rtdb::utf8Field(r.reason, sizeof(r.reason)).c_str());
            if (r.requestId == execCmd.requestId && r.resultCode == 1
                && reason == utf8Text("未选择")) {
                staleRejected = true;
            }
        }
        return staleRejected;
    }, kWaitMs), "role: stale control session cleared on demotion (execute rejected as unselected)");
    expectEq(front.controlDownCount(), 0, "role: stale execute is not dispatched");
    // 升主后断面上的值就是运行库的值：再写同一个值不算变位，写不同的值出一条。
    expectStatus(front.writeYx(DigitalValue{yxId, current, 0, 1700000301000LL, 0}), kOk,
                 "role: same value after promotion");
    expectStatus(front.writeYx(DigitalValue{yxId, current == 0.0 ? 1.0 : 0.0, 0,
                                            1700000302000LL, 0}),
                 kOk, "role: change after promotion");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTCOSLOG"), cosWhere) == cosBefore + 1;
    }, kWaitMs), "role: exactly one change-of-state row after promotion");
    QList<QStringList> rows;
    expectTrue(runQuery(verifier, QStringLiteral("SELECT COUNT(*), COUNT(DISTINCT LOCALID) FROM HTCOSLOG"),
                        &rows) && !rows.isEmpty() && rows.first()[0] == rows.first()[1],
               "role: no duplicate LOCALID after promotion");
    front.setNodeRole(arp::rtdb::NodeRoleUnknown);
}

// 第 9 项：五防放行（统一规则），系统参数与五防规则只在本临时库里加，每改一次重启 scada：
//   有五防、闭锁投入：要经五防的遥控（NEEDWFCHECK = 1）结果不是通过的拒绝、不下发，HTOPERATIONLOG 记原因，
//   不通过时 OPERATIONMSG 记违反的规则、规则的提示（按 arp_wf 的约定求出）与操作票；通过的照常下发；
//   WFINVALIDYK = 1（五防不可用时仍允许）的遥控不可用时下发并写明，未经五防照样拒绝；NEEDWFCHECK = 0 的不查；
//   闭锁退出：不拦，不通过照实写进记录；没有五防（ISWFEXIST = 0）：不查，记录不额外写。
void scenarioWfLock(RtdbMng &front, arp::db::Database *verifier, QProcess *scada,
                    const Paths &paths, const QString &iniPath, const QString &instance,
                    qint64 ctrlId, qint64 yxId)
{
    const qint64 allowId = 901;
    const qint64 freeId = 902;
    QString error;
    const QString controlRow = QStringLiteral(
        "INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, NODEALIAID, "
        "UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, CONTROLTYPE, CONDITIONEXPID, "
        "CLOSESEQINNODE, TRIPSEQINNODE, NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP, WFINVALIDYK) "
        "VALUES (%1, 'wf %1', 1, 1, 1, 1, 1, 1, 4, 0, 0, 1, 0, 0, 0, 0, %2, 0, %3)");
    expectTrue(verifier->exec(QStringLiteral("INSERT INTO SYSINFOTABLE (SERVERMODE, CONTROLSTATE, "
                                             "ISWFEXIST, WFLOCK) VALUES (0, 0, 1, 1)"),
                              &error)
                   && verifier->exec(QStringLiteral("UPDATE RTCONTROL SET NEEDWFCHECK = 1 WHERE "
                                                    "CTRLSIGNALID = %1").arg(ctrlId),
                                     &error)
                   && verifier->exec(controlRow.arg(allowId).arg(1).arg(1), &error)
                   && verifier->exec(controlRow.arg(freeId).arg(0).arg(0), &error),
               "wf: five-prevention on, lock on and three controls set in the temporary database");
    // 五防规则与提示（arp_wf 的约定）：规则 77 要遥信是 9（永远不满足），不满足时提示编码 5。
    expectTrue(verifier->exec(QStringLiteral(
                                  "INSERT INTO CFGWFRULE (ID, RULEID, SITEID, WFEQUIPSN, RULETYPE, "
                                  "WFEXP, VALID) VALUES (1, 77, 1, 'wf77', 1, "
                                  "'NEED(EQ(yx(%1), 9), 5)', 1)")
                                  .arg(yxId),
                              &error)
                   && verifier->exec(QStringLiteral(
                                         "INSERT INTO CFGWFRULEWARNINGTYPE (ID, WARNINGTYPEID, "
                                         "WARNINGCODE, WARNINGINFO) VALUES (1, 1, 5, '接地刀闸未拉开')"),
                                     &error),
               "wf: rule 77 and its warning added in the temporary database");
    const auto restart = [&](const char *name) {
        expectTrue(restartScada(scada, paths, iniPath, instance), name);
    };
    restart("wf: scada restarted with five-prevention and the lock on");

    const auto send = [&front](qint64 id, qint64 step, qint64 wfResult, qint64 ruleId) {
        CommandValue command = makeCommand(id, 0, 1, 1.0, step);
        command.wfResult = wfResult;
        command.wfRuleId = ruleId;
        command.ticketId = ruleId != 0 ? 8 : 0;
        command.ticketItem = ruleId != 0 ? 1 : 0;
        arp::rtdb::copyUtf8Field("操作员甲", command.operatorName, sizeof(command.operatorName));
        arp::rtdb::copyUtf8Field("监护人乙", command.supervisorName, sizeof(command.supervisorName));
        return front.writeCommand(command) == kOk;
    };
    const auto rows = [verifier](qint64 id, const QString &where) {
        return countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                       QStringLiteral("CTRLSIGID = %1 AND %2").arg(id).arg(where));
    };
    const auto logged = [&rows](qint64 id, const QString &where) {
        return waitUntil([&]() { return rows(id, where) >= 1; }, kWaitMs);
    };
    CommandValue down = CommandValue();
    // 选择下发了就撤销，留给下一项。
    const auto sentDownThenCancel = [&](qint64 id, qint64 wfResult, const char *name) {
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down) && down.CTRLSIGNALID == id
                       && down.controlStep == 1,
                   name);
        expectTrue(send(id, 3, wfResult, 0), "wf: cancel queued");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down) && down.controlStep == 3,
                   "wf: cancel sent down");
    };

    // 1. 有五防、闭锁投入、要经五防的遥控：按结果判。
    expectTrue(send(ctrlId, 1, arp::rtdb::WfResultRejected, 77), "wf: rejected select queued");
    expectTrue(logged(ctrlId, QStringLiteral("OPERATIONRESULT = '五防不通过' AND OPERATIONMSG = "
                                             "'违反五防规则 77：接地刀闸未拉开；操作票 8 第 1 项' "
                                             "AND OPERATORNAME = '操作员甲'")),
               "wf: rejected select logged with the violated rule, its warning and the ticket");
    // 规则表里没有的规则号：只记规则号。
    expectTrue(send(ctrlId, 1, arp::rtdb::WfResultRejected, 78), "wf: unknown rule select queued");
    expectTrue(logged(ctrlId, QStringLiteral("OPERATIONRESULT = '五防不通过' AND OPERATIONMSG = "
                                             "'违反五防规则 78；操作票 8 第 1 项'")),
               "wf: a rule without a warning records the rule number only");
    expectTrue(send(ctrlId, 1, arp::rtdb::WfResultUnchecked, 0), "wf: unchecked select queued");
    expectTrue(logged(ctrlId, QStringLiteral("OPERATIONRESULT = '未经五防'")),
               "wf: unchecked select refused");
    expectTrue(send(ctrlId, 1, arp::rtdb::WfResultUnavailable, 0), "wf: unavailable select queued");
    expectTrue(logged(ctrlId, QStringLiteral("OPERATIONRESULT = '五防不可用'")),
               "wf: select refused while five-prevention is unavailable");
    expectEq(front.controlDownCount(), 0, "wf: refused selects are not sent down");
    expectTrue(send(ctrlId, 1, arp::rtdb::WfResultPassed, 0), "wf: passed select queued");
    sentDownThenCancel(ctrlId, arp::rtdb::WfResultPassed, "wf: passed select sent down");

    // 2. WFINVALIDYK = 1：未经五防照样拒绝；五防不可用时按设置下发，记录写明。
    expectTrue(send(allowId, 1, arp::rtdb::WfResultUnchecked, 0),
               "wf: unchecked select on the allow-when-unavailable control queued");
    expectTrue(logged(allowId, QStringLiteral("OPERATIONRESULT = '未经五防'")),
               "wf: allow-when-unavailable control still refuses an unchecked select");
    expectEq(front.controlDownCount(), 0, "wf: unchecked select is not sent down");
    expectTrue(send(allowId, 1, arp::rtdb::WfResultUnavailable, 0),
               "wf: unavailable select on the allow-when-unavailable control queued");
    sentDownThenCancel(allowId, arp::rtdb::WfResultUnavailable,
                       "wf: select sent down while five-prevention is unavailable");
    expectTrue(logged(allowId, QStringLiteral("OPERATIONRESULT = '选择成功' AND OPERATIONMSG = "
                                              "'五防不可用，按设置允许'")),
               "wf: the operation row says five-prevention was unavailable and allowed by setting");

    // 3. NEEDWFCHECK = 0 的遥控不查五防：不通过也下发，记录不额外写。
    expectTrue(send(freeId, 1, arp::rtdb::WfResultRejected, 77),
               "wf: rejected select on a control without five-prevention queued");
    sentDownThenCancel(freeId, arp::rtdb::WfResultRejected,
                       "wf: a control without five-prevention is sent down whatever the result");
    expectTrue(logged(freeId, QStringLiteral("OPERATIONRESULT = '选择成功' AND OPERATIONMSG = "
                                             "'操作票 8 第 1 项'")),
               "wf: no five-prevention remark for a control without five-prevention");

    // 4. 闭锁退出：不拦，不通过照实写进记录。
    expectTrue(verifier->exec(QStringLiteral("UPDATE SYSINFOTABLE SET WFLOCK = 0"), &error),
               "wf: lock switched off in the temporary database");
    restart("wf: scada restarted with the lock off");
    expectTrue(send(ctrlId, 1, arp::rtdb::WfResultRejected, 77),
               "wf: rejected select with the lock off queued");
    sentDownThenCancel(ctrlId, arp::rtdb::WfResultRejected,
                       "wf: lock off sends a rejected select down");
    expectTrue(logged(ctrlId, QStringLiteral(
                                  "OPERATIONRESULT = '选择成功' AND OPERATIONMSG = "
                                  "'五防不通过（违反五防规则 77：接地刀闸未拉开），五防闭锁已退出，"
                                  "未拦；操作票 8 第 1 项'")),
               "wf: lock off records the rejection it let through");

    // 5. 没有五防（ISWFEXIST = 0）：闭锁投入也不查，记录不额外写。
    expectTrue(verifier->exec(QStringLiteral("UPDATE SYSINFOTABLE SET ISWFEXIST = 0, WFLOCK = 1"),
                              &error),
               "wf: five-prevention switched off in the temporary database");
    restart("wf: scada restarted without five-prevention");
    const qint64 plainBefore = rows(ctrlId, QStringLiteral("OPERATIONRESULT = '选择成功' AND "
                                                           "OPERATIONMSG = '操作票 8 第 1 项'"));
    expectTrue(send(ctrlId, 1, arp::rtdb::WfResultRejected, 77),
               "wf: rejected select without five-prevention queued");
    sentDownThenCancel(ctrlId, arp::rtdb::WfResultRejected,
                       "wf: without five-prevention a rejected select is sent down");
    expectTrue(waitUntil([&]() {
        return rows(ctrlId, QStringLiteral("OPERATIONRESULT = '选择成功' AND "
                                           "OPERATIONMSG = '操作票 8 第 1 项'"))
               == plainBefore + 1;
    }, kWaitMs), "wf: without five-prevention the row has no five-prevention remark");
}

// 远方/就地（用户 2026-11-17 定）：库里投入远方/就地闭锁 REMOTELOCALLOCK、位置信号 REMOTELOCALYXID 指向一个
// 遥信，scada 重启后按命令来源放行：位置信号合（远方）时只下发调度来的，分（就地）时只下发本站的；
// HTOPERATIONLOG.ORIGSTATION 记发令来源。
void scenarioRemoteLocal(RtdbMng &front, arp::db::Database *verifier, QProcess *scada,
                         const Paths &paths, const QString &iniPath, const QString &instance,
                         qint64 ctrlId, qint64 positionId)
{
    QString error;
    expectTrue(verifier->exec(QStringLiteral("UPDATE SYSINFOTABLE SET ISWFEXIST = 0, WFLOCK = 0, "
                                             "REMOTELOCALLOCK = 1, REMOTELOCALYXID = %1")
                                  .arg(positionId),
                              &error),
               "remote/local: lock on with a position signal in the temporary database");
    expectTrue(restartScada(scada, paths, iniPath, instance),
               "remote/local: scada restarted with the lock on");
    qint64 when = 1700000300000LL;
    const auto position = [&](double value, const char *name) {
        when += 1000;
        expectStatus(front.writeYx(DigitalValue{positionId, value, 0, when, 0}), kOk, name);
        // scada 取空遥信队列之后，运行库里的位置才是新的；再等一轮循环。
        expectTrue(waitUntil([&]() { return front.yxCount() == 0; }, kWaitMs), name);
        QThread::msleep(200);
    };
    const auto send = [&front, ctrlId](qint64 step, qint64 source) {
        CommandValue command = makeCommand(ctrlId, 0, 1, 1.0, step);
        command.wfResult = arp::rtdb::WfResultPassed;
        command.source = source;
        if (source == arp::rtdb::CommandSourceDispatch) {
            command.sourcePort = 11;
            command.sourceChannel = 1;
            arp::rtdb::copyUtf8Field("合成调度", command.sourceName, sizeof(command.sourceName));
        } else {
            arp::rtdb::copyUtf8Field("操作员站", command.sourceName, sizeof(command.sourceName));
            arp::rtdb::copyUtf8Field("操作员甲", command.operatorName, sizeof(command.operatorName));
            arp::rtdb::copyUtf8Field("监护人乙", command.supervisorName,
                                     sizeof(command.supervisorName));
        }
        return front.writeCommand(command) == kOk;
    };
    const auto logged = [verifier, ctrlId](const QString &where) {
        return waitUntil([&]() {
            return countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                           QStringLiteral("CTRLSIGID = %1 AND %2").arg(ctrlId).arg(where))
                   >= 1;
        }, kWaitMs);
    };
    CommandValue down = CommandValue();
    const auto sentDown = [&](qint64 step) {
        return waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
               && front.popControlDown(&down) && down.CTRLSIGNALID == ctrlId
               && down.controlStep == step;
    };

    // 远方：本站人机的拒，不下发；调度的下发，记录写「调度：通道名」。
    position(1.0, "remote/local: position switched to remote");
    expectTrue(send(1, arp::rtdb::CommandSourceLocalHmi), "remote/local: local select queued");
    expectTrue(logged(QStringLiteral("OPERATIONRESULT = '远方位置，本站不能操作' AND "
                                     "ORIGSTATION = '本站人机（操作员站）'")),
               "remote/local: remote position refuses the local select and logs its origin");
    expectEq(front.controlDownCount(), 0, "remote/local: the refused local select is not sent down");
    expectTrue(send(1, arp::rtdb::CommandSourceDispatch), "remote/local: dispatch select queued");
    expectTrue(sentDown(1), "remote/local: remote position sends the dispatch select down");
    expectTrue(logged(QStringLiteral("OPERATIONRESULT = '选择成功' AND ORIGSTATION = '调度：合成调度'")),
               "remote/local: the dispatch select row records the dispatch channel");
    expectTrue(send(3, arp::rtdb::CommandSourceDispatch) && sentDown(3),
               "remote/local: the dispatch cancel is sent down");

    // 就地：调度的拒，本站的下发。
    position(0.0, "remote/local: position switched to local");
    expectTrue(send(1, arp::rtdb::CommandSourceDispatch), "remote/local: dispatch select queued");
    expectTrue(logged(QStringLiteral("OPERATIONRESULT = '就地位置，调度不能操作' AND "
                                     "ORIGSTATION = '调度：合成调度'")),
               "remote/local: local position refuses the dispatch select");
    expectEq(front.controlDownCount(), 0,
             "remote/local: the refused dispatch select is not sent down");
    expectTrue(send(1, arp::rtdb::CommandSourceLocalHmi) && sentDown(1),
               "remote/local: local position sends the local select down");
    expectTrue(send(3, arp::rtdb::CommandSourceLocalHmi) && sentDown(3),
               "remote/local: the local cancel is sent down");
}

// 在线改了配置（改库）后 scada 重装，运行状态不丢、不出假事件：按统一入口的写法记一个版本
// （CFGMODIFYINDEXLOG 一行，RTMODIFYONLINE 每条改动一行），把遥测的上限调高、加一个遥测点。宿主查到新版本
// 写进段头，scada 重装：限值调高的点不等新现场值就按新限值恢复（断面越限状态清零、记恢复）；新加的点照常判越限；
// 遥信的运行状态还在（重装后一次真实的变位照常记 HTCOSLOG）。
// SCADA-01 / SCADA-02 端到端回归：
// 1) SCADA-02：RTANALOG.YCMAXVALUE 越量程置 Overflow、RTDIGITAL.KEEPFROM* 防抖、SYSINFOTABLE.OPERTIMEOUT 生效；
// 2) SCADA-01(a)：RTDIGITAL.LINKCTRLID 关联位置遥信回填，NEEDCHECKSTATE 真实校验缺失/无效品质/同态/异态；
// 3) SCADA-01(b)：操作人/监护人服务端实核（空操作人、空监护人、同人拦截；调度与自动来源豁免）；
// 4) SCADA-01(b)：RTCONTROL.CONDITIONEXPID 调用计算引擎实算（缺失点/假/品质无效/缺表达式故障安全拒收，满足后放行）。
void scenarioScada01And02(RtdbMng &front, arp::db::Database *verifier, QProcess *scada,
                          const Paths &paths, const QString &iniPath, const QString &instance)
{
    const qint64 ctrlNeedState = 9501;
    const qint64 ctrlCond = 9502;
    const qint64 ctrlCondMissing = 9503;
    const qint64 yxLinked = 9601;
    const qint64 yxCond = 9602;
    const qint64 yxDebounce = 9603;
    const qint64 ycMaxTest = 9701;
    QString error;

    const QStringList sqls = QStringList()
        << QStringLiteral("UPDATE SYSINFOTABLE SET ISWFEXIST = 0, WFLOCK = 0, REMOTELOCALLOCK = 0, "
                          "OPERTIMEOUT = 2, YKOPERCHECK = 1, YKMON = 1, "
                          "YTYKOPERPERSONCHECK = 1, YTYKMONPERSONCHECK = 1, "
                          "FORCEOPENORCLOSECHECK = 0")
        << QStringLiteral("INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, "
                          "PROPERTY, SIGNALGRADE, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, "
                          "ALARMAVAILBLE, ALARMTOP, ALARMTOPDEATH, ALARMBOTTOM, ALARMBOTTOMDEATH, "
                          "ALARMGRADE, ALARMHITOP, ALARMHITOPDEATH, ALARMLOWBOTTOM, "
                          "ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, PTORCT, TIMESPARA, ADDPARA, "
                          "SIGUNITNAMEID, SENSITY, CALCID, STOREMODE, LINKCTRLID, SCALE, SCOPE, "
                          "YCMAXVALUE) VALUES (%1, '最大量程遥测', 1, 1, 0, 0, 0, 1, 1, 1, 91, "
                          "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 50.0)")
               .arg(ycMaxTest)
        << QStringLiteral("INSERT INTO RTDIGITAL (YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, "
                          "EQUIPID, PROPERTY, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, "
                          "POINTID, ALARMFLAGOPEN, ALARMFLAGCLOSE, LINKCTRLID, CALCID, "
                          "ALWAYSONOFF, OPENALWAYSONOFF, CLOSEALWAYSONOFF) "
                          "VALUES (%1, '联动开关位置', 1, 1, 1, 0, 0, 1, 1, 1, 0, 91, 0, 0, %2, "
                          "0, 0, 0, 0)")
               .arg(yxLinked)
               .arg(ctrlNeedState)
        << QStringLiteral("INSERT INTO RTDIGITAL (YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, "
                          "EQUIPID, PROPERTY, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, "
                          "POINTID, ALARMFLAGOPEN, ALARMFLAGCLOSE, CALCID, ALWAYSONOFF, "
                          "OPENALWAYSONOFF, CLOSEALWAYSONOFF) "
                          "VALUES (%1, '条件闭锁遥信', 1, 1, 1, 0, 0, 1, 1, 1, 0, 92, 0, 0, "
                          "0, 0, 0, 0)")
               .arg(yxCond)
        << QStringLiteral("INSERT INTO RTDIGITAL (YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, "
                          "EQUIPID, PROPERTY, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, "
                          "POINTID, ALARMFLAGOPEN, ALARMFLAGCLOSE, CALCID, ALWAYSONOFF, "
                          "OPENALWAYSONOFF, CLOSEALWAYSONOFF, KEEPFROMOPENTOOTHER, "
                          "KEEPFROMCLOSETOOTHER) "
                          "VALUES (%1, '防抖遥信', 1, 1, 1, 0, 0, 1, 1, 1, 0, 93, 0, 0, "
                          "0, 0, 0, 0, 1, 1)")
               .arg(yxDebounce)
        << QStringLiteral("INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, "
                          "EQUIPID, NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, "
                          "STOPPOINTID, CONTROLTYPE, CONDITIONEXPID, SETTINGVALUE, CLOSESEQINNODE, "
                          "TRIPSEQINNODE, NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP, WFINVALIDYK) "
                          "VALUES (%1, '需核态遥控', 1, 1, 1, 1, 1, 1, 91, 91, 0, 1, 0, 0, 0, 0, "
                          "1, 0, 0, 0)")
               .arg(ctrlNeedState)
        << QStringLiteral("INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, "
                          "EQUIPID, NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, "
                          "STOPPOINTID, CONTROLTYPE, CONDITIONEXPID, SETTINGVALUE, CLOSESEQINNODE, "
                          "TRIPSEQINNODE, NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP, WFINVALIDYK) "
                          "VALUES (%1, '带条件遥控', 1, 1, 1, 1, 1, 1, 92, 92, 0, 1, 501, 0, 0, "
                          "0, 0, 0, 0, 0)")
               .arg(ctrlCond)
        << QStringLiteral("INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, "
                          "EQUIPID, NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, "
                          "STOPPOINTID, CONTROLTYPE, CONDITIONEXPID, SETTINGVALUE, CLOSESEQINNODE, "
                          "TRIPSEQINNODE, NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP, WFINVALIDYK) "
                          "VALUES (%1, '缺表达式遥控', 1, 1, 1, 1, 1, 1, 93, 93, 0, 1, 999, 0, 0, "
                          "0, 0, 0, 0, 0)")
               .arg(ctrlCondMissing)
        << QStringLiteral("INSERT INTO RTSCRIPTEXPRESSINFO (SCRIPTID, SCRIPTTYPE, SCRIPTEXP) "
                          "VALUES (501, 1, 'yx(9602) == 1 and yc(9701) < 100.0')");
    for (int i = 0; i < sqls.size(); ++i) {
        expectTrue(verifier->exec(sqls.at(i), &error), "scada01/02: seed db sql ok");
    }
    expectTrue(restartScada(scada, paths, iniPath, instance),
               "scada01/02: scada restarted with SCADA-01/02 fixture");

    CommandValue down = CommandValue();
    while (front.popControlDown(&down)) {
    }
    arp::rtdb::QueueCursor cursor = front.cursorAtEnd(arp::rtdb::kQueueControlResult);
    const auto waitOutcomeByReq = [&](qint64 reqId, ControlResult *out) {
        return waitUntil([&]() {
            std::vector<ControlResult> batch;
            std::uint64_t lost = 0;
            front.readControlResultSince(&cursor, &batch, 64, &lost);
            for (std::size_t i = 0; i < batch.size(); ++i) {
                if (batch[i].source == arp::rtdb::ControlResultSourceScada
                    && batch[i].requestId == reqId) {
                    *out = batch[i];
                    return true;
                }
            }
            return false;
        }, kWaitMs);
    };
    const auto buildCmd = [](qint64 id, qint64 operType, qint64 step, qint64 source,
                             const char *op, const char *sup) {
        CommandValue cmd = makeCommand(id, 1, operType, 0.0, step);
        cmd.source = source;
        cmd.requestId = arp::rtdb::newRequestId();
        cmd.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        if (op != nullptr && op[0] != '\0') {
            arp::rtdb::copyUtf8Field(op, cmd.operatorName, sizeof(cmd.operatorName));
        }
        if (sup != nullptr && sup[0] != '\0') {
            arp::rtdb::copyUtf8Field(sup, cmd.supervisorName, sizeof(cmd.supervisorName));
        }
        return cmd;
    };

    // --- SCADA-02(a): RTANALOG.YCMAXVALUE = 50.0 -> 输入 60.0 必须打上 Overflow (0x01) ---
    expectStatus(front.writeYc(AnalogValue{ycMaxTest, 60.0, 0, 1700000800000LL, 0}), kOk,
                 "scada02: write yc exceeding YCMAXVALUE");
    expectTrue(waitUntil([&]() {
        AnalogValue img = AnalogValue::empty();
        return front.readYc(ycMaxTest, &img) && (img.STATUS & 0x01) != 0;
    }, kWaitMs), "scada02: YCMAXVALUE loaded and sets Overflow quality bit");

    // --- SCADA-02(b): RTDIGITAL.KEEPFROMOPENTOOTHER = 1s 防抖 ---
    const qint64 debounceT0 = 1700000810000LL;
    expectStatus(front.writeYx(DigitalValue{yxDebounce, 0.0, 0, debounceT0, 0}), kOk,
                 "scada02: debounce initial 0");
    expectTrue(waitUntil([&]() {
        DigitalValue img = DigitalValue::empty();
        return front.readYx(yxDebounce, &img) && img.REALVALUE == 0.0;
    }, kWaitMs), "scada02: debounce baseline 0 established");
    expectStatus(front.writeYx(DigitalValue{yxDebounce, 1.0, 0, debounceT0 + 200, 0}), kOk,
                 "scada02: debounce transient 1");
    expectTrue(waitUntil([&]() { return front.yxCount() == 0; }, kWaitMs),
               "scada02: debounce transient drained");
    QThread::msleep(120);
    DigitalValue debImg = DigitalValue::empty();
    expectTrue(front.readYx(yxDebounce, &debImg) && debImg.REALVALUE == 0.0,
               "scada02: KEEPFROMOPENTOOTHER holds old value during debounce window");

    // --- SCADA-02(c): SYSINFOTABLE.OPERTIMEOUT = 2s 生效（3s 前的命令应被判定过期）---
    {
        CommandValue oldCmd = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceLocalHmi,
                                       "操作员甲", "监护人乙");
        oldCmd.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch() - 3500;
        expectStatus(front.writeCommand(oldCmd), kOk, "scada02: 3.5s stale cmd queued");
        ControlResult res = ControlResult::empty();
        expectTrue(waitOutcomeByReq(oldCmd.requestId, &res) && res.resultCode == 2
                       && reasonOf(res) == "遥控命令已过期，拒绝执行",
                   "scada02: SYSINFOTABLE.OPERTIMEOUT=2s rejects 3.5s stale command");
    }

    // --- SCADA-01(a): RTDIGITAL.LINKCTRLID + NEEDCHECKSTATE = 1 ---
    {
        // 1) 关联遥信 9601 尚未有断面数据 -> 缺少位置遥信
        CommandValue cmd = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceLocalHmi,
                                    "操作员甲", "监护人乙");
        expectStatus(front.writeCommand(cmd), kOk, "scada01: NEEDCHECKSTATE before yx queued");
        ControlResult res = ControlResult::empty();
        expectTrue(waitOutcomeByReq(cmd.requestId, &res) && res.resultCode == 1
                       && reasonOf(res) == "缺少位置遥信",
                   "scada01: NEEDCHECKSTATE rejects missing linked digital");
        expectEq(front.controlDownCount(), 0, "scada01: missing yx not dispatched");

        // 2) 关联遥信品质无效（Invalid = 0x80） -> 位置遥信品质无效
        expectStatus(front.writeYx(DigitalValue{yxLinked, 0.0, 0x80, 1700000820000LL, 0}), kOk,
                     "scada01: write invalid quality linked yx");
        expectTrue(waitUntil([&]() { return front.yxCount() == 0; }, kWaitMs),
                   "scada01: invalid linked yx drained");
        QThread::msleep(60);
        CommandValue cmdBadQ = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceLocalHmi,
                                        "操作员甲", "监护人乙");
        expectStatus(front.writeCommand(cmdBadQ), kOk, "scada01: bad quality yx cmd queued");
        expectTrue(waitOutcomeByReq(cmdBadQ.requestId, &res) && res.resultCode == 1
                       && reasonOf(res) == "位置遥信品质无效",
                   "scada01: NEEDCHECKSTATE rejects invalid quality linked digital");

        // 3) 关联遥信合位（1，品质良好）-> 合闸报「状态不需操作」
        expectStatus(front.writeYx(DigitalValue{yxLinked, 1.0, 0, 1700000821000LL, 0}), kOk,
                     "scada01: write close linked yx");
        expectTrue(waitUntil([&]() { return front.yxCount() == 0; }, kWaitMs),
                   "scada01: close linked yx drained");
        QThread::msleep(60);
        CommandValue cmdSame = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceLocalHmi,
                                        "操作员甲", "监护人乙");
        expectStatus(front.writeCommand(cmdSame), kOk, "scada01: same-state close queued");
        expectTrue(waitOutcomeByReq(cmdSame.requestId, &res) && res.resultCode == 1
                       && reasonOf(res) == "状态不需操作",
                   "scada01: NEEDCHECKSTATE rejects close when linked digital is already closed");

        // 4) 关联遥信分位（0，品质良好）-> 合闸选择成功并下发，随后撤销清理
        expectStatus(front.writeYx(DigitalValue{yxLinked, 0.0, 0, 1700000822000LL, 0}), kOk,
                     "scada01: write open linked yx");
        expectTrue(waitUntil([&]() { return front.yxCount() == 0; }, kWaitMs),
                   "scada01: open linked yx drained");
        QThread::msleep(60);
        CommandValue cmdOk = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceLocalHmi,
                                      "操作员甲", "监护人乙");
        expectStatus(front.writeCommand(cmdOk), kOk, "scada01: valid open->close select queued");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down) && down.CTRLSIGNALID == ctrlNeedState
                       && down.controlStep == 1,
                   "scada01: LINKCTRLID populated and NEEDCHECKSTATE allows valid close");
        CommandValue cancelOk = buildCmd(ctrlNeedState, 1, 3, arp::rtdb::CommandSourceLocalHmi,
                                         "操作员甲", "监护人乙");
        expectStatus(front.writeCommand(cancelOk), kOk, "scada01: cancel cleanup queued");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down) && down.controlStep == 3,
                   "scada01: cancel cleanup sent down");
    }

    // --- SCADA-01(b): 服务端操作人/监护人核验 ---
    {
        ControlResult res = ControlResult::empty();
        // 空操作人 -> 未经操作人确认
        CommandValue noOp = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceLocalHmi,
                                     "", "监护人乙");
        expectStatus(front.writeCommand(noOp), kOk, "scada01: empty operator queued");
        expectTrue(waitOutcomeByReq(noOp.requestId, &res) && res.resultCode == 1
                       && reasonOf(res) == "未经操作人确认",
                   "scada01: server rejects empty operatorName on LocalHmi");

        // 空监护人 -> 未经监护人确认
        CommandValue noSup = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceLocalHmi,
                                      "操作员甲", "");
        expectStatus(front.writeCommand(noSup), kOk, "scada01: empty supervisor queued");
        expectTrue(waitOutcomeByReq(noSup.requestId, &res) && res.resultCode == 1
                       && reasonOf(res) == "未经监护人确认",
                   "scada01: server rejects empty supervisorName on LocalHmi");

        // 操作人与监护人同名 -> 未经监护人确认（OPERATIONMSG 写明二人不能相同）
        CommandValue sameOp = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceTicket,
                                       "操作员甲", "操作员甲");
        expectStatus(front.writeCommand(sameOp), kOk, "scada01: identical op/sup queued");
        expectTrue(waitOutcomeByReq(sameOp.requestId, &res) && res.resultCode == 1
                       && reasonOf(res) == "未经监护人确认",
                   "scada01: server rejects identical operator and supervisor on Ticket");
        expectTrue(waitUntil([&]() {
            return countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                           QStringLiteral("CTRLSIGID = %1 AND OPERATIONRESULT = '未经监护人确认' "
                                          "AND OPERATIONMSG LIKE '%监护人不能与操作人相同%'")
                               .arg(ctrlNeedState))
                   >= 1;
        }, kWaitMs), "scada01: duplicate operator/supervisor reason logged");

        // 调度远方与自动控制来源（无本地人名）照常放行
        CommandValue dispOk = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceDispatch,
                                       "", "");
        dispOk.sourceChannel = 1;
        arp::rtdb::copyUtf8Field("省调", dispOk.sourceName, sizeof(dispOk.sourceName));
        expectStatus(front.writeCommand(dispOk), kOk, "scada01: dispatch without local names queued");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down) && down.CTRLSIGNALID == ctrlNeedState,
                   "scada01: Dispatch source bypasses local HMI operator/supervisor check");
        CommandValue dispCancel = buildCmd(ctrlNeedState, 1, 3, arp::rtdb::CommandSourceDispatch,
                                           "", "");
        dispCancel.sourceChannel = 1;
        expectStatus(front.writeCommand(dispCancel), kOk, "scada01: dispatch cancel queued");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down),
                   "scada01: dispatch cancel sent down");

        // source == Unknown(0) 且空监护人在 YTYKMONPERSONCHECK != 0 下严格拒收（禁止旁路监护核验）
        CommandValue unknownNoSup = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceUnknown,
                                             "操作员甲", "");
        expectStatus(front.writeCommand(unknownNoSup), kOk,
                     "scada01: Unknown source empty supervisor queued");
        expectTrue(waitOutcomeByReq(unknownNoSup.requestId, &res) && res.resultCode == 1
                       && reasonOf(res) == "未经监护人确认",
                   "scada01: Unknown source cannot bypass YTYKMONPERSONCHECK with empty supervisor");

        // CommandSourceMaintDebug（维护调试对点单人操作：op == sup）放行，但空操作人仍拒绝
        CommandValue maintNoOp = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceMaintDebug,
                                          "", "");
        expectStatus(front.writeCommand(maintNoOp), kOk,
                     "scada01: MaintDebug empty operator queued");
        expectTrue(waitOutcomeByReq(maintNoOp.requestId, &res) && res.resultCode == 1
                       && reasonOf(res) == "未经操作人确认",
                   "scada01: MaintDebug still requires non-empty operatorName");

        CommandValue maintOk = buildCmd(ctrlNeedState, 1, 1, arp::rtdb::CommandSourceMaintDebug,
                                        "维护丙", "维护丙");
        expectStatus(front.writeCommand(maintOk), kOk, "scada01: MaintDebug single-user queued");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down) && down.CTRLSIGNALID == ctrlNeedState,
                   "scada01: MaintDebug allows single maintenance operator without dual supervisor");
        CommandValue maintCancel = buildCmd(ctrlNeedState, 1, 3, arp::rtdb::CommandSourceMaintDebug,
                                            "维护丙", "维护丙");
        expectStatus(front.writeCommand(maintCancel), kOk, "scada01: MaintDebug cancel queued");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down),
                   "scada01: MaintDebug cancel sent down");
    }

    // --- SCADA-01(b): RTCONTROL.CONDITIONEXPID 实时条件求值 ---
    {
        ControlResult res = ControlResult::empty();
        // 1) 依赖点 yx(9602) 缺失 -> 故障安全拒收「条件不满足」
        CommandValue condMiss = buildCmd(ctrlCond, 1, 1, arp::rtdb::CommandSourceLocalHmi,
                                         "操作员甲", "监护人乙");
        expectStatus(front.writeCommand(condMiss), kOk, "scada01: cond with missing yx queued");
        expectTrue(waitOutcomeByReq(condMiss.requestId, &res) && res.resultCode == 1
                       && reasonOf(res) == "条件不满足",
                   "scada01: CONDITIONEXPID fails closed when dependent point is missing");

        // 2) yx(9602)=0, yc(9701)=40.0 -> 表达式为假 -> 拒收「条件不满足」
        expectStatus(front.writeYx(DigitalValue{yxCond, 0.0, 0, 1700000830000LL, 0}), kOk,
                     "scada01: write yxCond=0");
        expectStatus(front.writeYc(AnalogValue{ycMaxTest, 40.0, 0, 1700000830000LL, 0}), kOk,
                     "scada01: write yc=40");
        expectTrue(waitUntil([&]() { return front.yxCount() == 0 && front.ycCount() == 0; },
                             kWaitMs),
                   "scada01: cond points drained");
        QThread::msleep(60);
        CommandValue condFalse = buildCmd(ctrlCond, 1, 1, arp::rtdb::CommandSourceLocalHmi,
                                          "操作员甲", "监护人乙");
        expectStatus(front.writeCommand(condFalse), kOk, "scada01: cond false queued");
        expectTrue(waitOutcomeByReq(condFalse.requestId, &res) && res.resultCode == 1
                       && reasonOf(res) == "条件不满足",
                   "scada01: CONDITIONEXPID rejects when Lua expression evaluates false");

        // 3) yx(9602)=1 且 yc(9701)=40.0 (good) -> 表达式为真 -> 放行下发！
        expectStatus(front.writeYx(DigitalValue{yxCond, 1.0, 0, 1700000831000LL, 0}), kOk,
                     "scada01: write yxCond=1");
        expectTrue(waitUntil([&]() { return front.yxCount() == 0; }, kWaitMs),
                   "scada01: yxCond=1 drained");
        QThread::msleep(60);
        CommandValue condTrue = buildCmd(ctrlCond, 1, 1, arp::rtdb::CommandSourceLocalHmi,
                                         "操作员甲", "监护人乙");
        expectStatus(front.writeCommand(condTrue), kOk, "scada01: cond true queued");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down) && down.CTRLSIGNALID == ctrlCond
                       && down.controlStep == 1,
                   "scada01: CONDITIONEXPID allows control when Lua expression evaluates true");
        CommandValue condCancel = buildCmd(ctrlCond, 1, 3, arp::rtdb::CommandSourceLocalHmi,
                                           "操作员甲", "监护人乙");
        expectStatus(front.writeCommand(condCancel), kOk, "scada01: cond cancel queued");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down),
                   "scada01: cond cancel sent down");

        // 4) CONDITIONEXPID=999 在 RTSCRIPTEXPRESSINFO/RTCALCULATION 均不存在 -> 故障安全拒收
        CommandValue condUndef = buildCmd(ctrlCondMissing, 1, 1, arp::rtdb::CommandSourceLocalHmi,
                                          "操作员甲", "监护人乙");
        expectStatus(front.writeCommand(condUndef), kOk, "scada01: undefined cond id queued");
        expectTrue(waitOutcomeByReq(condUndef.requestId, &res) && res.resultCode == 1
                       && reasonOf(res) == "条件不满足",
                   "scada01: undefined CONDITIONEXPID fails closed");
    }
}

// Phase 3 端到端回归：SEAM-02（回执 requestId 严格核对）、SCADA-03（poll 防抖/延时越限与 SOE 断面回写 + 迟到历史 SOE 拦截）、
// SCADA-04（Selected 下行队列满无条件释放会话且记真实拒绝原因）、SCADA-06（瞬时锁库失败后自动重试重载）、
// SCADA-07（备机重启不剥离主机同步的人工置数且不写 HTOPERATIONLOG）。
void scenarioPhase3Regressions(RtdbMng &front, arp::db::Database *verifier, QProcess *scada,
                               const Paths &paths, const QString &iniPath,
                               const QString &manualPath, const QString &instance)
{
    const qint64 ctrlTest = 9801;
    const qint64 yxDebounce = 9811;
    const qint64 yxSoe = 9812;
    const qint64 ycDelay = 9821;
    const qint64 ycReload = 9822;
    QString error;

    const QStringList seedSql = QStringList()
        << QStringLiteral("UPDATE SYSINFOTABLE SET ISWFEXIST = 0, WFLOCK = 0, REMOTELOCALLOCK = 0, "
                          "OPERTIMEOUT = 15, YKOPERCHECK = 1, YKMON = 1, "
                          "YTYKOPERPERSONCHECK = 1, YTYKMONPERSONCHECK = 1, "
                          "FORCEOPENORCLOSECHECK = 1")
        << QStringLiteral("INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, "
                          "EQUIPID, NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, "
                          "STOPPOINTID, CONTROLTYPE, CONDITIONEXPID, SETTINGVALUE, CLOSESEQINNODE, "
                          "TRIPSEQINNODE, NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP, WFINVALIDYK) "
                          "VALUES (%1, 'P3测试遥控', 1, 1, 1, 1, 1, 1, 98, 98, 0, 1, 0, 0, 0, 0, "
                          "0, 0, 0, 0)")
               .arg(ctrlTest)
        << QStringLiteral("INSERT INTO RTDIGITAL (YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, "
                          "EQUIPID, PROPERTY, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, "
                          "POINTID, ALARMFLAGOPEN, ALARMFLAGCLOSE, CALCID, ALWAYSONOFF, "
                          "OPENALWAYSONOFF, CLOSEALWAYSONOFF, KEEPFROMOPENTOOTHER, "
                          "KEEPFROMCLOSETOOTHER) "
                          "VALUES (%1, 'P3防抖遥信', 1, 1, 1, 0, 0, 1, 1, 1, 0, 98, 0, 0, "
                          "0, 0, 0, 0, 1, 0)")
               .arg(yxDebounce)
        << QStringLiteral("INSERT INTO RTDIGITAL (YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, "
                          "EQUIPID, PROPERTY, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, "
                          "POINTID, ALARMFLAGOPEN, ALARMFLAGCLOSE, CALCID, ALWAYSONOFF, "
                          "OPENALWAYSONOFF, CLOSEALWAYSONOFF) "
                          "VALUES (%1, 'P3_SOE遥信', 1, 1, 1, 0, 0, 1, 1, 1, 0, 99, 0, 0, "
                          "0, 0, 0, 0)")
               .arg(yxSoe)
        << QStringLiteral("INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, "
                          "PROPERTY, SIGNALGRADE, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, "
                          "ALARMAVAILBLE, ALARMTOP, ALARMTOPDEATH, ALARMBOTTOM, ALARMBOTTOMDEATH, "
                          "ALARMGRADE, ALARMHITOP, ALARMHITOPDEATH, ALARMLOWBOTTOM, "
                          "ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, PTORCT, TIMESPARA, ADDPARA, "
                          "SIGUNITNAMEID, SENSITY, CALCID, STOREMODE, LINKCTRLID, SCALE, SCOPE, "
                          "YCMAXVALUE, ALARMDELAYTIMER) VALUES (%1, 'P3延时越限遥测', 1, 1, 0, 0, "
                          "0, 1, 1, 1, 98, 1, 100.0, 2.0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
                          "0, 0, 0, 1, 0, 0, 1)")
               .arg(ycDelay);
    for (int i = 0; i < seedSql.size(); ++i) {
        expectTrue(verifier->exec(seedSql.at(i), &error), "p3: seed fixture sql");
    }
    expectTrue(restartScada(scada, paths, iniPath, instance), "p3: restart scada with p3 fixture");

    CommandValue down = CommandValue::empty();
    while (front.popControlDown(&down)) {
    }
    arp::rtdb::QueueCursor resCursor = front.cursorAtEnd(arp::rtdb::kQueueControlResult);
    const auto waitOutcomeByReq = [&](qint64 reqId, ControlResult *out, int timeoutMs = kWaitMs) {
        return waitUntil([&]() {
            std::vector<ControlResult> batch;
            std::uint64_t lost = 0;
            front.readControlResultSince(&resCursor, &batch, 64, &lost);
            for (std::size_t i = 0; i < batch.size(); ++i) {
                if (batch[i].source == arp::rtdb::ControlResultSourceScada
                    && batch[i].requestId == reqId) {
                    *out = batch[i];
                    return true;
                }
            }
            return false;
        }, timeoutMs);
    };
    const auto makeNamedCmd = [&](qint64 id, qint64 step) {
        CommandValue cmd = makeCommand(id, 1, 1, 0.0, 1);
        cmd.controlStep = step;
        cmd.source = arp::rtdb::CommandSourceLocalHmi;
        cmd.requestId = arp::rtdb::newRequestId();
        arp::rtdb::copyUtf8Field("操作员甲", cmd.operatorName, sizeof(cmd.operatorName));
        arp::rtdb::copyUtf8Field("监护人乙", cmd.supervisorName, sizeof(cmd.supervisorName));
        return cmd;
    };

    // --- 1. SEAM-02：迟到失配 requestId 回执严禁误杀或误结案当前新会话 ---
    {
        const qint64 staleReqId = arp::rtdb::newRequestId();
        CommandValue selNew = makeNamedCmd(ctrlTest, 1);
        expectStatus(front.writeCommand(selNew), kOk, "seam02: queue new Select");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down) && down.requestId == selNew.requestId,
                   "seam02: new Select dispatched");

        // 注入一条带旧 requestId 的失败选择回执与执行失败回执：必须被忽略，不能撤销/结案当前 selNew 会话。
        ControlResult staleSelRej = makeReceipt(ctrlTest, 1, 1, QDateTime::currentMSecsSinceEpoch());
        staleSelRej.requestId = staleReqId;
        expectStatus(front.writeControlResult(staleSelRej), kOk, "seam02: inject stale Select reject");
        ControlResult staleExeRej = makeReceipt(ctrlTest, 2, 1, QDateTime::currentMSecsSinceEpoch());
        staleExeRej.requestId = staleReqId;
        expectStatus(front.writeControlResult(staleExeRej), kOk, "seam02: inject stale Execute reject");
        QThread::msleep(150);

        // 发送匹配 selNew.requestId 的选择成功回执：会话仍在，正常收到选择成功结论并可继续 Execute。
        ControlResult matchSelOk = makeReceipt(ctrlTest, 1, 0, QDateTime::currentMSecsSinceEpoch());
        matchSelOk.requestId = selNew.requestId;
        expectStatus(front.writeControlResult(matchSelOk), kOk, "seam02: matching Select ok");
        ControlResult out = ControlResult::empty();
        expectTrue(waitOutcomeByReq(selNew.requestId, &out) && out.resultCode == 0,
                   "seam02: matching Select conclusion delivered, session survived stale receipts");

        CommandValue exeNew = makeNamedCmd(ctrlTest, 2);
        expectStatus(front.writeCommand(exeNew), kOk, "seam02: queue Execute on surviving session");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down) && down.requestId == exeNew.requestId,
                   "seam02: Execute dispatched");

        // 再注入一条旧 requestId 的成功执行回执：不能提前伪造 exeNew 成功。
        ControlResult staleExeOk = makeReceipt(ctrlTest, 2, 0, QDateTime::currentMSecsSinceEpoch());
        staleExeOk.requestId = staleReqId;
        expectStatus(front.writeControlResult(staleExeOk), kOk, "seam02: inject stale Execute ok");
        QThread::msleep(150);

        // 发送匹配 exeNew.requestId 的真实执行回执完结会话。
        ControlResult matchExeOk = makeReceipt(ctrlTest, 2, 0, QDateTime::currentMSecsSinceEpoch());
        matchExeOk.requestId = exeNew.requestId;
        expectStatus(front.writeControlResult(matchExeOk), kOk, "seam02: matching Execute ok");
        expectTrue(waitOutcomeByReq(exeNew.requestId, &out) && out.resultCode == 0,
                   "seam02: matching Execute conclusion delivered");
    }

    // --- 2. SCADA-04：Selected 阶段因下行队列满失败时立即释放会话且 HTOPERATIONLOG 绝不错记「选择成功」 ---
    {
        const qint64 selectOkBefore = countOf(
            verifier, QStringLiteral("HTOPERATIONLOG"),
            QStringLiteral("CTRLSIGID = %1 AND OPERATIONRESULT = '%2'")
                .arg(ctrlTest)
                .arg(utf8Text("选择成功")));
        const qint64 fullBefore = countOf(
            verifier, QStringLiteral("HTOPERATIONLOG"),
            QStringLiteral("CTRLSIGID = %1 AND OPERATIONRESULT = '%2'")
                .arg(ctrlTest)
                .arg(utf8Text("遥控下行队列满")));

        // 塞满 controlDownQueue（容量 64）。
        CommandValue filler = CommandValue::empty();
        filler.CTRLSIGNALID = 77777;
        while (front.writeControlDown(filler) == kOk) {
        }

        CommandValue selBlocked = makeNamedCmd(ctrlTest, 1);
        expectStatus(front.writeCommand(selBlocked), kOk, "scada04: queue Select while downlink full");
        ControlResult out = ControlResult::empty();
        expectTrue(waitOutcomeByReq(selBlocked.requestId, &out) && out.resultCode == 1,
                   "scada04: HMI immediately receives Rejected when downlink queue is full");
        expectTrue(waitUntil([&]() {
            return countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                           QStringLiteral("CTRLSIGID = %1 AND OPERATIONRESULT = '%2'")
                               .arg(ctrlTest)
                               .arg(utf8Text("遥控下行队列满")))
                   == fullBefore + 1;
        }, kWaitMs), "scada04: HTOPERATIONLOG records真實拒绝原因 '遥控下行队列满'");
        expectEq(countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                         QStringLiteral("CTRLSIGID = %1 AND OPERATIONRESULT = '%2'")
                             .arg(ctrlTest)
                             .arg(utf8Text("选择成功"))),
                 selectOkBefore, "scada04: HTOPERATIONLOG never falsely logs '选择成功'");

        // 排空下行队列后无需等 15s OPERTIMEOUT，立即可再次成功 Select！
        while (front.popControlDown(&down)) {
        }
        CommandValue selRetry = makeNamedCmd(ctrlTest, 1);
        expectStatus(front.writeCommand(selRetry), kOk, "scada04: immediate retry Select queued");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down) && down.requestId == selRetry.requestId,
                   "scada04: session was immediately aborted (not locked 15s)");
        CommandValue cancelRetry = makeNamedCmd(ctrlTest, 3);
        expectStatus(front.writeCommand(cancelRetry), kOk, "scada04: cleanup cancel");
        expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                       && front.popControlDown(&down),
                   "scada04: cleanup cancel popped");
    }

    // --- 3. SCADA-03：poll() 触发的防抖 COS / 延时越限以及 SOE 回写 RTDB 断面与 unacked + 迟到历史 SOE 保护 ---
    {
        const qint64 t0 = QDateTime::currentMSecsSinceEpoch();
        expectStatus(front.writeYx(DigitalValue{yxDebounce, 0.0, 0, t0, 0}), kOk,
                     "scada03: seed yxDebounce=0");
        expectTrue(waitUntil([&]() { return front.yxCount() == 0; }, kWaitMs),
                   "scada03: seed yxDebounce drained");
        expectStatus(front.writeYx(DigitalValue{yxDebounce, 1.0, 0, t0 + 50, 0}), kOk,
                     "scada03: bounce yxDebounce 0->1 (1s debounce)");
        expectStatus(front.writeYc(AnalogValue{ycDelay, 120.0, 0, t0 + 50, 0}), kOk,
                     "scada03: write ycDelay=120 (>100, 1s alarm delay)");

        // 1s 后 poll() 结算：RTDB 断面的 REALVALUE / unacked 与 BREAKLIMIT 必须已同步更新！
        expectTrue(waitUntil([&]() {
            DigitalValue dImg = DigitalValue::empty();
            AnalogValue aImg = AnalogValue::empty();
            return front.readYx(yxDebounce, &dImg) && dImg.REALVALUE == 1.0 && dImg.unacked == 1
                   && front.readYc(ycDelay, &aImg) && aImg.BREAKLIMIT == 1;
        }, kWaitMs), "scada03: poll() writes back debounced YX REALVALUE/unacked and delayed YC BREAKLIMIT");

        // SOE 路径：先写 t0 时刻 0，再发 t0+200 准时 SOE(1) -> RTDB 断面更新为 1 且 unacked=1；
        // 再发 t0+100 迟到历史 SOE(0) -> 仅入 HTSOELOG，绝不把 RTDB 断面回滚为 0 或造假 COS！
        expectStatus(front.writeYx(DigitalValue{yxSoe, 0.0, 0, t0, 0}), kOk,
                     "scada03: seed yxSoe=0");
        expectTrue(waitUntil([&]() {
            DigitalValue dImg = DigitalValue::empty();
            return front.yxCount() == 0 && front.readYx(yxSoe, &dImg) && dImg.CURRENTTIMETAG == t0;
        }, kWaitMs), "scada03: yxSoe=0 seeded");
        expectStatus(front.writeSoe(SoeValue{yxSoe, 1.0, 0, t0 + 200}), kOk,
                     "scada03: on-time SOE 0->1 at t0+200");
        expectTrue(waitUntil([&]() {
            DigitalValue dImg = DigitalValue::empty();
            return front.readYx(yxSoe, &dImg) && dImg.REALVALUE == 1.0 && dImg.unacked == 1
                   && dImg.CURRENTTIMETAG == t0 + 200
                   && countOf(verifier, QStringLiteral("HTCOSLOG"),
                              QStringLiteral("YXID = %1").arg(yxSoe))
                      == 1;
        }, kWaitMs), "scada03: on-time SOE updates RTDB image, unacked, and writes 1 COS");

        expectStatus(front.writeSoe(SoeValue{yxSoe, 0.0, 0, t0 + 100}), kOk,
                     "scada03: late historical SOE(0) at t0+100 < t0+200");
        expectTrue(waitUntil([&]() {
            return countOf(verifier, QStringLiteral("HTSOELOG"),
                           QStringLiteral("YXID = %1").arg(yxSoe))
                   >= 2;
        }, kWaitMs), "scada03: late historical SOE written to HTSOELOG");
        QThread::msleep(150);
        DigitalValue afterLate = DigitalValue::empty();
        expectTrue(front.readYx(yxSoe, &afterLate) && afterLate.REALVALUE == 1.0
                       && afterLate.CURRENTTIMETAG == t0 + 200,
                   "scada03: late historical SOE does NOT roll back RTDB REALVALUE or timetag");
        expectEq(countOf(verifier, QStringLiteral("HTCOSLOG"),
                         QStringLiteral("YXID = %1").arg(yxSoe)),
                 1, "scada03: late historical SOE produces zero fake COS");
    }

    // --- 4. SCADA-06：重载期间瞬时锁库失败不提前 markConfigLoaded，锁释放后自动重试加载新点 ---
    {
        arp::db::Database blocker;
        expectTrue(blocker.loadFromIni(iniPath, &error) && blocker.open(&error),
                   "scada06: open blocker connection");
        expectTrue(blocker.exec(QStringLiteral("BEGIN EXCLUSIVE"), &error),
                   "scada06: acquire EXCLUSIVE lock to fail reload transiently");
        // 版本回退至 0 直接触发全量后台重装（无需 needsReload 查库），让 ScadaReloadThread 撞上锁库失败。
        expectStatus(front.publishConfigVersion(0), kOk, "scada06: publish rollback version 0");
        QThread::msleep(600);  // 超过 SQLite 200ms busy_timeout，确认首次后台重装已失败退出

        // 在同一事务内清空改库索引表（保持库版本 == 0，不触发第二次 configStamp 递增）并新增遥测点 ycReload。
        expectTrue(blocker.exec(QStringLiteral("DELETE FROM CFGMODIFYINDEXLOG"), &error)
                       && blocker.exec(QStringLiteral("DELETE FROM RTMODIFYONLINE"), &error)
                       && blocker.exec(
                              QStringLiteral(
                                  "INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, "
                                  "PROPERTY, SIGNALGRADE, TYPE, NODEALIAID, UNITID, UNITMODELID, "
                                  "POINTID, ALARMAVAILBLE, ALARMTOP, ALARMTOPDEATH, ALARMBOTTOM, "
                                  "ALARMBOTTOMDEATH, ALARMGRADE, ALARMHITOP, ALARMHITOPDEATH, "
                                  "ALARMLOWBOTTOM, ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, PTORCT, "
                                  "TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, CALCID, STOREMODE, "
                                  "LINKCTRLID, SCALE, SCOPE, YCMAXVALUE) VALUES (%1, 'P3重试遥测', "
                                  "1, 1, 0, 0, 0, 1, 1, 1, 108, 1, 50.0, 1.0, 0, 0, 0, 0, 0, 0, 0, "
                                  "0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0)")
                                  .arg(ycReload),
                              &error)
                       && blocker.exec(QStringLiteral("COMMIT"), &error),
                   "scada06: commit new point without bumping configStamp again");
        blocker.close();

        // 等待 ~1s 退避自动重试完成，发送越限样本验证新点 ycReload 已被自动重装生效！
        expectTrue(waitUntil([&]() {
            front.writeYc(AnalogValue{ycReload, 80.0, 0, QDateTime::currentMSecsSinceEpoch(), 0});
            AnalogValue img = AnalogValue::empty();
            return front.readYc(ycReload, &img) && img.BREAKLIMIT == 1;
        }, kWaitMs), "scada06: automatic reload retry succeeded after transient DB lock");
    }

    // --- 5. SCADA-07：备机态重启不执行 loadManual / releaseStaleHolds，不剥离同步人工置数也不写库 ---
    {
        const QString localNoKeep =
            QFileInfo(iniPath).absolutePath() + QStringLiteral("/p3_nokeep.ini");
        QFile f(localNoKeep);
        expectTrue(f.open(QIODevice::WriteOnly | QIODevice::Text), "scada07: write p3_nokeep.ini");
        f.write("[manual]\nalarm=false\nkeep=false\n");
        f.close();

        // 先在主机态置数 ycDelay 以生成磁盘 manualPath 记录，再停掉 scada，模拟备机从主机镜像接过置数态。
        expectTrue(sendManual(front, arp::rtdb::ManualActionSet, arp::rtdb::ManualPointAnalog,
                              ycDelay, 66.5),
                   "scada07: queue manual set on master");
        expectTrue(waitUntil([&]() {
            return analogIs(front, ycDelay, 66.5, 0x20, arp::rtdb::ManualStateSet)
                   && QFile::exists(manualPath);
        }, kWaitMs), "scada07: manual set active and manualPath saved");

        scada->kill();
        scada->waitForFinished(5000);

        // 模拟主机通过 ImageSync 同步到备机断面的另一个人工置数点（ycReload = 77.5，不在本地 manualPath 中！）。
        AnalogValue syncedManual = AnalogValue::empty();
        syncedManual.YCSIGNALID = ycReload;
        syncedManual.REALVALUE = 77.5;
        syncedManual.STATUS = 0x20;
        syncedManual.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        expectStatus(front.setManualYc(syncedManual, arp::rtdb::ManualStateSet), kOk,
                     "scada07: simulate primary-synced manual set on RTDB");

        const QString autoCancelWhere =
            QStringLiteral("CTRLTYPE = 101 AND OPERATIONRESULT = '%1'")
                .arg(utf8Text("重启后取消"));
        const qint64 autoCancelBefore =
            countOf(verifier, QStringLiteral("HTOPERATIONLOG"), autoCancelWhere);

        // 切为备机角色后带 keep=false 启动 scada：严禁取消置数写库，也严禁 releaseStaleHolds 剥离 ycReload！
        expectStatus(front.setNodeRole(arp::rtdb::NodeRoleStandby), kOk,
                     "scada07: set segment role to Standby before restart");
        expectTrue(startScada(scada, paths, iniPath, instance,
                              QStringList() << QStringLiteral("--local-config") << localNoKeep),
                   "scada07: scada started as Standby with keep=false");
        QThread::msleep(350);

        expectTrue(analogIs(front, ycDelay, 66.5, 0x20, arp::rtdb::ManualStateSet),
                   "scada07: Standby restart did NOT cancel manualPath point");
        expectTrue(analogIs(front, ycReload, 77.5, 0x20, arp::rtdb::ManualStateSet),
                   "scada07: Standby restart did NOT strip primary-synced manual point");
        expectEq(countOf(verifier, QStringLiteral("HTOPERATIONLOG"), autoCancelWhere),
                 autoCancelBefore,
                 "scada07: Standby restart wrote zero '重启后取消' rows to HTOPERATIONLOG");

        // 升主（回单机）后 promote() 接管两处人工置数，可正常人工取消。
        expectStatus(front.setNodeRole(arp::rtdb::NodeRoleUnknown), kOk,
                     "scada07: promote back to active");
        expectTrue(sendManual(front, arp::rtdb::ManualActionCancel, arp::rtdb::ManualPointAnalog,
                              ycDelay, 0.0)
                       && sendManual(front, arp::rtdb::ManualActionCancel,
                                     arp::rtdb::ManualPointAnalog, ycReload, 0.0),
                   "scada07: cancel adopted manual points after promotion");
        expectTrue(waitUntil([&]() {
            return front.manualState(arp::rtdb::ManualPointAnalog, ycDelay)
                       == arp::rtdb::ManualStateNone
                   && front.manualState(arp::rtdb::ManualPointAnalog, ycReload)
                          == arp::rtdb::ManualStateNone;
        }, kWaitMs), "scada07: promoted master cleanly cancels adopted manual points");
    }
}

void scenarioReload(RtdbMng &front, arp::db::Database *verifier, QProcess *scada, qint64 yxId,
                    qint64 ycId, double limit)
{
    const qint64 newPoint = 9001;
    expectStatus(front.writeYc(AnalogValue{ycId, limit + 10.0, 0, 1700000500000LL, 0}), kOk,
                 "reload: analog over its limit");
    expectTrue(waitUntil([&]() {
        AnalogValue now{0, 0.0, 0, 0, 0};
        return front.readYc(ycId, &now) && now.BREAKLIMIT != 0;
    }, kWaitMs), "reload: analog image is over the limit before the change");
    DigitalValue digital{0, 0.0, 0, 0, 0};
    expectTrue(front.readYx(yxId, &digital), "reload: yx image present");
    const QString recoveredWhere =
        QStringLiteral("SIGNALID = %1 AND RECOVERD = 1").arg(ycId);
    const qint64 recoveredBefore =
        countOf(verifier, QStringLiteral("HTBREAKLIMITLOG"), recoveredWhere);
    const qint64 cosBefore =
        countOf(verifier, QStringLiteral("HTCOSLOG"), QStringLiteral("YXID = %1").arg(yxId));

    QList<QStringList> top;
    runQuery(verifier, QStringLiteral("SELECT MAX(INDEXID) FROM CFGMODIFYINDEXLOG"), &top);
    const qint64 version =
        (top.isEmpty() || top.first().isEmpty() ? 0 : top.first().first().toLongLong()) + 1;
    QString error;
    const QStringList sql = QStringList()
        << QStringLiteral("UPDATE RTANALOG SET ALARMTOP = %1 WHERE YCSIGNALID = %2")
               .arg(limit + 100.0)
               .arg(ycId)
        << QStringLiteral(
               "INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, PROPERTY, "
               "SIGNALGRADE, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, ALARMAVAILBLE, "
               "ALARMTOP, ALARMTOPDEATH, ALARMBOTTOM, ALARMBOTTOMDEATH, ALARMGRADE, ALARMHITOP, "
               "ALARMHITOPDEATH, ALARMLOWBOTTOM, ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, PTORCT, "
               "TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, CALCID, STOREMODE, LINKCTRLID, SCALE, "
               "SCOPE, YCMAXVALUE) VALUES (%1, 'new point', 1, 1, 0, 0, 0, 1, 1, 1, %1, 1, 10, 1, "
               "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0)")
               .arg(newPoint)
        << QStringLiteral("INSERT INTO CFGMODIFYINDEXLOG (ID, INDEXID, MODIFYTIME, SAVEHISTORY, "
                          "MODIFYUSER, SAVEUSER, INDEXTYPE) VALUES (%1, %1, "
                          "'2026-11-17 09:00:00', 1, 'check', 'check', 1)")
               .arg(version)
        << QStringLiteral("INSERT INTO RTMODIFYONLINE (ID, TABLETYPE, TABLENAME, RECORDID, "
                          "MODIFYTIME, UPDATEDBVERSION, MODIFYTYPE, DBTYPE) VALUES (%1, 0, "
                          "'RTANALOG', %2, '2026-11-17 09:00:00', %3, 2, 0)")
               .arg(version * 10)
               .arg(ycId)
               .arg(version)
        << QStringLiteral("INSERT INTO RTMODIFYONLINE (ID, TABLETYPE, TABLENAME, RECORDID, "
                          "MODIFYTIME, UPDATEDBVERSION, MODIFYTYPE, DBTYPE) VALUES (%1, 0, "
                          "'RTANALOG', %2, '2026-11-17 09:00:00', %3, 1, 0)")
               .arg(version * 10 + 1)
               .arg(newPoint)
               .arg(version);
    bool written = true;
    for (const QString &statement : sql) {
        written = written && verifier->exec(statement, &error);
    }
    expectTrue(written, "reload: configuration change committed with a version");

    QByteArray output;
    expectTrue(waitForToken(scada, QByteArrayLiteral("configuration reloaded incrementally"),
                            &output, kWaitMs),
               "reload: scada incrementally reloaded the configuration");
    expectTrue(output.contains("analog +1 -0"), "reload: the new analog point was added");
    expectTrue(waitUntil([&]() {
        AnalogValue now{0, 0.0, 0, 0, 0};
        return front.readYc(ycId, &now) && now.BREAKLIMIT == 0;
    }, kWaitMs), "reload: raised limit clears the image limit state without a new sample");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTBREAKLIMITLOG"), recoveredWhere)
               > recoveredBefore;
    }, kWaitMs), "reload: the recovery under the new limit is recorded");

    expectStatus(front.writeYc(AnalogValue{newPoint, 20.0, 0, 1700000510000LL, 0}), kOk,
                 "reload: new point over its limit");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTBREAKLIMITLOG"),
                       QStringLiteral("SIGNALID = %1").arg(newPoint)) >= 1;
    }, kWaitMs), "reload: the new point is judged against its limit");

    const double flipped = digital.REALVALUE > 0.5 ? 0.0 : 1.0;
    expectStatus(front.writeYx(DigitalValue{yxId, flipped, 0, 1700000520000LL, 0}), kOk,
                 "reload: real change of the yx after the reload");
    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTCOSLOG"),
                       QStringLiteral("YXID = %1").arg(yxId)) > cosBefore;
    }, kWaitMs), "reload: the change after the reload is recorded (yx state was kept)");

    // 第二段：删掉新加点且 RTMODIFYONLINE 记 RECORDID=0，验证后台全量重装线程 + 主线程原子切换。
    const qint64 fullVersion = version + 1;
    const QStringList fullSql = QStringList()
        << QStringLiteral("DELETE FROM RTANALOG WHERE YCSIGNALID = %1").arg(newPoint)
        << QStringLiteral("INSERT INTO CFGMODIFYINDEXLOG (ID, INDEXID, MODIFYTIME, SAVEHISTORY, "
                          "MODIFYUSER, SAVEUSER, INDEXTYPE) VALUES (%1, %1, "
                          "'2026-11-17 09:05:00', 1, 'check', 'check', 1)")
               .arg(fullVersion)
        << QStringLiteral("INSERT INTO RTMODIFYONLINE (ID, TABLETYPE, TABLENAME, RECORDID, "
                          "MODIFYTIME, UPDATEDBVERSION, MODIFYTYPE, DBTYPE) VALUES (%1, 0, "
                          "'RTANALOG', 0, '2026-11-17 09:05:00', %2, 3, 0)")
               .arg(fullVersion * 10)
               .arg(fullVersion);
    bool fullWritten = true;
    for (const QString &statement : fullSql) {
        fullWritten = fullWritten && verifier->exec(statement, &error);
    }
    expectTrue(fullWritten, "reload: full background reload version committed");
    QByteArray bgOutput;
    expectTrue(waitForToken(scada, QByteArrayLiteral("configuration reloaded ("), &bgOutput, kWaitMs),
               "reload: scada completed background full reload");
    expectTrue(bgOutput.contains("analog +0 -1"),
               "reload: background full reload removed the deleted analog point");
}

// P1-1 回归：遥信/遥测队列溢出后只写断面兜底并递增 overflowGen，scada 必须逐点比对并补生 COS/未确认/越限。
void scenarioOverflowReconcile(RtdbMng &front, arp::db::Database *verifier, qint64 yxId,
                               qint64 ycId, double limit)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // 先把遥测恢复到正常范围内，确保下面溢出写入越限值必出新越限记录。
    expectStatus(front.writeYc(AnalogValue{ycId, limit - 10.0, 0, now - 1000LL, 0}), kOk,
                 "overflow: bring analog below limit");
    expectTrue(waitUntil([&]() {
        AnalogValue cur{0, 0.0, 0, 0, 0};
        return front.readYc(ycId, &cur) && cur.BREAKLIMIT == 0;
    }, kWaitMs), "overflow: analog returned below limit");

    DigitalValue beforeYx{0, 0.0, 0, 0, 0};
    expectTrue(front.readYx(yxId, &beforeYx), "overflow: read baseline yx image");
    // 先确认该遥信，确保下面验证的 unacked == 1 来自溢出补录。
    AckValue ack = AckValue();
    ack.YXSIGNALID = yxId;
    ack.CURRENTTIMETAG = now;
    arp::rtdb::copyUtf8Field("测试员", ack.ackPerson, sizeof(ack.ackPerson));
    expectStatus(front.writeAck(ack), kOk, "overflow: ack baseline yx");
    expectTrue(waitUntil([&]() {
        DigitalValue cur{0, 0.0, 0, 0, 0};
        return front.readYx(yxId, &cur) && cur.unacked == 0;
    }, kWaitMs), "overflow: baseline yx ack cleared unacked flag");

    const double flipped = beforeYx.REALVALUE > 0.5 ? 0.0 : 1.0;
    const qint64 cosBefore =
        countOf(verifier, QStringLiteral("HTCOSLOG"), QStringLiteral("YXID = %1").arg(yxId));
    const qint64 limitBefore =
        countOf(verifier, QStringLiteral("HTBREAKLIMITLOG"),
                QStringLiteral("SIGNALID = %1").arg(ycId));

    // 模拟前置队列满（kQueueFull）时的断面兜底写入：不入队，只更新断面并递增 overflowGen。
    expectStatus(front.updateYxImageFromField(DigitalValue{yxId, flipped, 0, now + 100LL, 0}), kOk,
                 "overflow: update yx image from field bypassing queue");
    expectStatus(front.updateYcImageFromField(AnalogValue{ycId, limit + 25.0, 0, now + 100LL, 0}),
                 kOk, "overflow: update yc image from field bypassing queue");

    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTCOSLOG"),
                       QStringLiteral("YXID = %1 AND YXNAME LIKE '%队列溢出补录%'").arg(yxId))
               >= 1;
    }, kWaitMs), "overflow: scada reconciled yx image and logged overflow COS");
    expectTrue(countOf(verifier, QStringLiteral("HTCOSLOG"), QStringLiteral("YXID = %1").arg(yxId))
                   > cosBefore,
               "overflow: yx COS count grew");
    expectTrue(waitUntil([&]() {
        DigitalValue after{0, 0.0, 0, 0, 0};
        return front.readYx(yxId, &after) && after.REALVALUE == flipped && after.unacked == 1;
    }, kWaitMs), "overflow: reconciled yx marked unacked on image");

    expectTrue(waitUntil([&]() {
        return countOf(verifier, QStringLiteral("HTBREAKLIMITLOG"),
                       QStringLiteral("SIGNALID = %1").arg(ycId))
               > limitBefore;
    }, kWaitMs), "overflow: scada reconciled yc image and logged break-limit");
    expectTrue(waitUntil([&]() {
        AnalogValue after{0, 0.0, 0, 0, 0};
        return front.readYc(ycId, &after) && after.BREAKLIMIT != 0;
    }, kWaitMs), "overflow: reconciled yc image carries BREAKLIMIT");
}

// P1-2 回归：超过 OPERTIMEOUT 的滞后/重放遥控命令必须被 scada 拒绝，不下发下行队列并写操作记录。
void scenarioExpiredCommand(RtdbMng &front, arp::db::Database *verifier, qint64 ctrlId)
{
    arp::rtdb::QueueCursor cursor = front.cursorAtEnd(arp::rtdb::kQueueControlResult);
    const qint64 before = countOf(
        verifier, QStringLiteral("HTOPERATIONLOG"),
        QStringLiteral("CTRLSIGID = %1 AND OPERATIONRESULT = '遥控命令已过期，拒绝执行'")
            .arg(ctrlId));

    CommandValue stale = makeCommand(ctrlId, 0, 1, 1.0, 1);
    stale.wfResult = arp::rtdb::WfResultPassed;
    stale.requestId = arp::rtdb::newRequestId();
    // 60 秒前的旧时标，远超默认 OPERTIMEOUT（15 秒）。
    stale.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch() - 60000LL;
    arp::rtdb::copyUtf8Field("操作员旧", stale.operatorName, sizeof(stale.operatorName));
    expectStatus(front.writeCommand(stale), kOk, "expired-cmd: enqueued stale select command");

    ControlResult outcome = ControlResult();
    expectTrue(nextOutcome(front, &cursor, ctrlId, 1, &outcome)
                   && outcome.resultCode == 2 && outcome.requestId == stale.requestId
                   && reasonOf(outcome) == "遥控命令已过期，拒绝执行",
               "expired-cmd: scada rejected stale command with timeout conclusion");
    expectEq(static_cast<long long>(front.controlDownCount()), 0,
             "expired-cmd: stale command was NOT dispatched to controlDownQueue");
    expectTrue(waitUntil([&]() {
        return countOf(
                   verifier, QStringLiteral("HTOPERATIONLOG"),
                   QStringLiteral("CTRLSIGID = %1 AND OPERATIONRESULT = '遥控命令已过期，拒绝执行'")
                       .arg(ctrlId))
               > before;
    }, kWaitMs), "expired-cmd: rejection recorded in HTOPERATIONLOG");
}

void printUsage()
{
    std::printf("usage: arp_scada_process_check --host <arp_rtdbmng> --scada <arp_scada> "
                "--driver <arp_db_sqlite> --schema <01_schema.sql> --fixture <fixture.sql>\n");
}

// 挂牌硬闭锁（零轮询窗口）：在远方允许调度遥控的前提下，不改配置版本直接往库里挂「禁止合闸」牌，
// scada 受理远方调度合闸命令前同步复核库表，立即以「挂牌硬闭锁」拒收、绝不写下行队列、记入 HTOPERATIONLOG；
// 摘牌后立即恢复放行。
void scenarioSafetySign(RtdbMng &front, arp::db::Database *verifier, qint64 ctrlId,
                        qint64 positionId)
{
    // 上一场景（scenarioRemoteLocal）把远方/就地开关留在了就地（0）；切回远方（1），确保调度遥控本身可通行。
    expectStatus(front.writeYx(
                     DigitalValue{positionId, 1.0, 0, QDateTime::currentMSecsSinceEpoch(), 0}),
                 kOk, "safety sign: switch position to remote for dispatch");
    expectTrue(waitUntil([&]() { return front.yxCount() == 0; }, kWaitMs),
               "safety sign: scada drained remote position update");
    QThread::msleep(200);

    QList<QStringList> eqRows;
    if (!runQuery(verifier,
                  QStringLiteral("SELECT EQUIPID FROM RTCONTROL WHERE CTRLSIGNALID = %1")
                      .arg(ctrlId),
                  &eqRows)
        || eqRows.isEmpty()) {
        expectTrue(false, "safety sign: query EQUIPID of control");
        return;
    }
    const qint64 equipId = eqRows.first().first().toLongLong();
    if (equipId <= 0) {
        expectTrue(false, "safety sign: fixture control has valid EQUIPID");
        return;
    }
    QString error;
    expectTrue(
        verifier->exec(QStringLiteral(
                           "INSERT INTO \"CFGSIGNMODEL\" (\"SIGNID\", \"SIGNNAME\", \"BANOBJECT\", "
                           "\"BANTYPE\", \"ORGSIZEX\", \"ORGSIZEY\", \"SHOWTYPE\") "
                           "VALUES (701, '禁止合闸，有人工作', 0, 1, 64, 32, 1)"),
                       &error)
            && verifier->exec(
                QStringLiteral(
                    "INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", \"EQUIPID\", \"POINTX\", "
                    "\"POINTY\", \"SIZEX\", \"SIZEY\", \"CREATEPERSON\", \"CREATETIME\", "
                    "\"SIGNONLINE\") VALUES (701, 701, %1, 0, 0, 64, 32, '检修甲', "
                    "'2026-11-29 12:00:00', 1)")
                    .arg(equipId),
                &error),
        "safety sign: insert active ban-close sign without bumping config version");

    // 刻意不发布配置版本：验证 scada 在 handleCommand 时同步复核数据库，0ms 窗口即拦远方调度遥控。
    arp::rtdb::QueueCursor cursor = front.cursorAtEnd(arp::rtdb::kQueueControlResult);
    CommandValue dispatchCmd = makeCommand(ctrlId, 0, 1, 0.0, 1);  // Close Select
    dispatchCmd.source = arp::rtdb::CommandSourceDispatch;
    dispatchCmd.sourceChannel = 1;
    dispatchCmd.wfResult = arp::rtdb::WfResultPassed;
    dispatchCmd.requestId = arp::rtdb::newRequestId();
    arp::rtdb::copyUtf8Field("调度：省调通道", dispatchCmd.operatorName,
                             sizeof(dispatchCmd.operatorName));
    arp::rtdb::copyUtf8Field("省调通道", dispatchCmd.sourceName, sizeof(dispatchCmd.sourceName));
    expectStatus(front.writeCommand(dispatchCmd), kOk,
                 "safety sign: dispatch close select queued");

    ControlResult outcome = ControlResult();
    expectTrue(nextOutcome(front, &cursor, ctrlId, 1, &outcome) && outcome.resultCode == 1
                   && outcome.requestId == dispatchCmd.requestId
                   && reasonOf(outcome) == "挂牌硬闭锁",
               "safety sign: scada hard-blocks dispatch close immediately");
    CommandValue down = CommandValue();
    expectTrue(!front.popControlDown(&down),
               "safety sign: hard-blocked dispatch control never enters downlink queue");
    expectTrue(
        waitUntil(
            [&]() {
                return countOf(verifier, QStringLiteral("HTOPERATIONLOG"),
                               QStringLiteral("CTRLSIGID = %1 AND OPERATIONRESULT = '挂牌硬闭锁' "
                                              "AND ORIGSTATION = '调度：省调通道'")
                                   .arg(ctrlId))
                       >= 1;
            },
            kWaitMs),
        "safety sign: refusal audited in HTOPERATIONLOG");

    // 摘牌后恢复允许：远方调度合闸选择成功进入下行队列，随后撤销清理会话。
    expectTrue(verifier->exec(
                   QStringLiteral("UPDATE \"HISSIGNDATA\" SET \"SIGNONLINE\" = 0, "
                                  "\"OVERPERSON\" = '检修甲', \"OVERTIME\" = '2026-11-29 12:10:00' "
                                  "WHERE \"ID\" = 701"),
                   &error),
               "safety sign: remove active sign in DB");
    CommandValue retryCmd = dispatchCmd;
    retryCmd.requestId = arp::rtdb::newRequestId();
    retryCmd.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    expectStatus(front.writeCommand(retryCmd), kOk,
                 "safety sign: dispatch close select after untagging queued");
    expectTrue(waitUntil([&]() { return front.controlDownCount() >= 1; }, kWaitMs)
                   && front.popControlDown(&down) && down.CTRLSIGNALID == ctrlId
                   && down.controlStep == 1,
               "safety sign: dispatch close allowed after sign removed");
    CommandValue cancelCmd = retryCmd;
    cancelCmd.controlStep = 3;
    cancelCmd.requestId = arp::rtdb::newRequestId();
    cancelCmd.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    expectStatus(front.writeCommand(cancelCmd), kOk, "safety sign: cancel cleanup queued");
    expectTrue(nextOutcome(front, &cursor, ctrlId, 3, &outcome) && outcome.resultCode == 0,
               "safety sign: cancel cleanup succeeded");
    if (front.popControlDown(&down)) {
    }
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
        "main", "arp_scada 进程与事件入库的端到端自检（临时 SQLite 库，合成数据）。"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption(QCommandLineOption(QStringLiteral("host"),
                                        QCoreApplication::translate("main", "arp_rtdbmng 路径"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("scada"),
                                        QCoreApplication::translate("main", "arp_scada 路径"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("driver"),
                                        QCoreApplication::translate("main", "arp_db_sqlite 驱动路径"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("schema"),
                                        QCoreApplication::translate("main", "01_schema.sql 路径"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("fixture"),
                                        QCoreApplication::translate("main", "合成夹具 SQL 路径"),
                                        QStringLiteral("path")));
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
    paths.driver = parser.value(QStringLiteral("driver"));
    paths.schema = parser.value(QStringLiteral("schema"));
    paths.fixture = parser.value(QStringLiteral("fixture"));
    if (paths.host.isEmpty() || paths.scada.isEmpty() || paths.driver.isEmpty()
        || paths.schema.isEmpty() || paths.fixture.isEmpty()) {
        std::fprintf(stderr, "%s: all paths are required\n", kProgramName);
        printUsage();
        return 2;
    }

    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        std::fprintf(stderr, "%s: cannot create a temporary directory\n", kProgramName);
        return 1;
    }
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("scada_check.db"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("db.ini"));
    // arp_scada 缺省把落地文件放在数据库配置文件旁边，这里取同一个位置。
    const QString spoolPath = QDir(tempDir.path()).filePath(QStringLiteral("arp_scada_spool.json"));
    writeIni(iniPath, paths.driver, dbPath);

    // 建库：先用本进程连上临时库，执行结构脚本与合成夹具。
    arp::db::Database setup;
    QString error;
    if (!setup.loadFromIni(iniPath, &error) || !setup.open(&error)) {
        std::fprintf(stderr, "%s: cannot open temporary database: %s\n", kProgramName,
                     error.toUtf8().constData());
        return 1;
    }
    int statements = 0;
    expectTrue(setup.execScript(paths.schema, &statements, &error), "schema script runs");
    expectTrue(setup.execScript(paths.fixture, &statements, &error), "fixture script runs");
    // 合成夹具里遥测都没有限值。这里只在本临时库里给第一个遥测点开一个上限，越限用例才有对象。
    expectTrue(setup.exec(QStringLiteral(
                              "UPDATE RTANALOG SET ALARMAVAILBLE = 1, ALARMTOP = 50, "
                              "ALARMTOPDEATH = 1 WHERE YCSIGNALID = (SELECT MIN(YCSIGNALID) FROM RTANALOG)"),
                          &error),
               "test enables one analog limit in the temporary database");
    // 设点用的遥控行：短浮点设点（control_type::SetpointFloat = 6），只在本临时库里加。
    expectTrue(setup.exec(QStringLiteral(
                              "INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, "
                              "EQUIPID, NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, "
                              "STOPPOINTID, CONTROLTYPE, CONDITIONEXPID, CLOSESEQINNODE, "
                              "TRIPSEQINNODE, NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP) VALUES "
                              "(%1, 'setpoint', 1, 1, 1, 1, 1, 1, 3, 0, 0, 6, 0, 0, 0, 0, 0, 0)")
                              .arg(kSetpointId),
                          &error),
               "test adds a setpoint control row in the temporary database");

    // 从夹具取一个遥信点、一个带限值的遥测点、一个遥控点。
    QList<QStringList> digital;
    QList<QStringList> analog;
    QList<QStringList> control;
    expectTrue(runQuery(&setup, QStringLiteral("SELECT YXSIGNALID FROM RTDIGITAL ORDER BY YXSIGNALID"),
                        &digital) && !digital.isEmpty(), "fixture has a yx point");
    expectTrue(runQuery(&setup, QStringLiteral("SELECT YCSIGNALID, ALARMTOP FROM RTANALOG "
                                               "WHERE ALARMTOP > 0 ORDER BY YCSIGNALID"),
                        &analog) && !analog.isEmpty(), "fixture has an analog point with a limit");
    expectTrue(runQuery(&setup, QStringLiteral("SELECT CTRLSIGNALID FROM RTCONTROL "
                                               "ORDER BY CTRLSIGNALID"),
                        &control) && !control.isEmpty(), "fixture has a control point");
    setup.close();

    if (g_failed != 0 || digital.isEmpty() || analog.isEmpty() || control.isEmpty()) {
        std::fprintf(stderr, "%s failed %d\n", kProgramName, g_failed);
        return 1;
    }
    const qint64 yxId = digital.first().first().toLongLong();
    const qint64 ycId = analog.first().first().toLongLong();
    const double limit = analog.first()[1].toDouble();
    const qint64 ctrlId = control.first().first().toLongLong();

    // 起两个子进程：宿主与 arp_scada。
    const QString instance = QStringLiteral("scada_check_%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
    QProcess host;
    host.setProcessChannelMode(QProcess::MergedChannels);
    QString hostProg;
    QStringList hostArgs;
    arp::core::resolveServiceLaunch(
        paths.host,
        QStringList() << QStringLiteral("--instance") << instance << QStringLiteral("--analog")
                      << QStringLiteral("256") << QStringLiteral("--digital")
                      << QStringLiteral("256") << QStringLiteral("--yc-queue")
                      << QStringLiteral("256") << QStringLiteral("--yx-queue")
                      << QStringLiteral("256") << QStringLiteral("--soe-queue")
                      << QStringLiteral("256") << QStringLiteral("--command-queue")
                      << QStringLiteral("64") << QStringLiteral("--control-result-queue")
                      << QStringLiteral("64") << QStringLiteral("--control-down-queue")
                      << QStringLiteral("64") << QStringLiteral("--power") << QStringLiteral("16")
                      << QStringLiteral("--db-config") << iniPath
                      << QStringLiteral("--config-poll-ms") << QStringLiteral("100"),
        &hostProg, &hostArgs);
    host.start(hostProg, hostArgs);
    QByteArray hostOutput;
    if (!host.waitForStarted(kStartTimeoutMs) || !waitForToken(&host, "ARP_READY", &hostOutput, kStartTimeoutMs)) {
        std::fprintf(stderr, "%s: host did not become ready\n", kProgramName);
        stopHost(&host);
        return 1;
    }

    QProcess scada;
    scada.setProcessChannelMode(QProcess::MergedChannels);
    arp::core::prepareGracefulStop(&scada);
    QString scadaProg;
    QStringList scadaArgs;
    arp::core::resolveServiceLaunch(paths.scada,
                                    QStringList() << QStringLiteral("--instance") << instance
                                                  << QStringLiteral("--db-config") << iniPath,
                                    &scadaProg, &scadaArgs);
    scada.start(scadaProg, scadaArgs);
    QByteArray scadaOutput;
    if (!scada.waitForStarted(kStartTimeoutMs)
        || !waitForToken(&scada, "ARP_READY", &scadaOutput, kStartTimeoutMs)) {
        std::fprintf(stderr, "%s: scada did not become ready\n", kProgramName);
        std::fprintf(stderr, "%s", scadaOutput.constData());
        scada.kill();
        stopHost(&host);
        return 1;
    }

    // 人机与前置的身份：本进程以附着者的身份读写实时库。
    RtdbMng &front = RtdbMng::instance();
    expectStatus(front.attachShared(instance.toStdString()), kOk, "front attaches the segment");

    // 验证库：另一条连接，只读。
    arp::db::Database verifier;
    expectTrue(verifier.loadFromIni(iniPath, &error) && verifier.open(&error),
               "verifier opens the database");

    if (g_clock.elapsed() < kBudgetMs && g_failed == 0) {
        scenarioEvents(front, &verifier, yxId, ycId, limit);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioRestartKeepsState(front, &verifier, &scada, paths, iniPath, instance, yxId, ycId,
                                  limit);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioUnackedFromDatabase(front, &verifier, &scada, paths, iniPath, instance, yxId);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioAck(front, &verifier, yxId);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioControl(front, &verifier, ctrlId);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioSetpoint(front, &verifier, kSetpointId);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioSequences(&verifier);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioPower(front);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioOutage(front, &verifier, yxId, iniPath);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioSpool(front, &verifier, &scada, paths, iniPath, instance, spoolPath, yxId);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioSpoolDedupAndStorm(front, &verifier, &scada, paths, iniPath, instance, spoolPath,
                                   yxId);
    }
    // arp_scada 缺省把人工点的本机记录放在数据库配置文件旁边。
    const QString manualPath
        = QDir(tempDir.path()).filePath(QStringLiteral("arp_scada_manual.json"));
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioManual(front, &verifier, yxId, ycId, limit, manualPath);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioManualRestart(front, &verifier, &scada, paths, iniPath, instance, manualPath, ycId,
                              limit);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioRole(front, &verifier, yxId, ctrlId);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioWfLock(front, &verifier, &scada, paths, iniPath, instance, ctrlId, yxId);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        // 位置信号用最后一个遥信，不碰前面场景用的那个（只有一个遥信时只好共用）。
        const qint64 positionId = digital.last().first().toLongLong();
        scenarioRemoteLocal(front, &verifier, &scada, paths, iniPath, instance, ctrlId,
                            positionId);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioOverflowReconcile(front, &verifier, yxId, ycId, limit);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioExpiredCommand(front, &verifier, ctrlId);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        const qint64 positionId = digital.last().first().toLongLong();
        scenarioSafetySign(front, &verifier, ctrlId, positionId);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioReload(front, &verifier, &scada, yxId, ycId, limit);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioScada01And02(front, &verifier, &scada, paths, iniPath, instance);
    }
    if (g_clock.elapsed() < kBudgetMs) {
        scenarioPhase3Regressions(front, &verifier, &scada, paths, iniPath, manualPath, instance);
    }

    front.close();
    verifier.close();
    scada.kill();
    scada.waitForFinished(5000);
    stopHost(&host);

    if (g_clock.elapsed() >= kBudgetMs) {
        std::fprintf(stderr, "%s: exceeded the %d ms budget\n", kProgramName, kBudgetMs);
        return 1;
    }
    if (g_failed == 0) {
        std::printf("%s ok\n", kProgramName);
        return 0;
    }
    std::fprintf(stderr, "%s failed %d\n", kProgramName, g_failed);
    return 1;
}
