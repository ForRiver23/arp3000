/*
 * arp_hisstore_check：历史存储的自检。
 *
 * 用法：arp_hisstore_check <arp_rtdbmng> <arp_hisstore> <arp_db_sqlite 驱动路径>
 *                          <01_schema.sql> <synthetic_fixture.sql> <hisstore_fixture.sql>
 *       arp_hisstore_check --help | --version
 *
 * 先做不起进程的单元核对：曲线编码、日记录的首次有效采样、统计、整点值。
 * 再起子进程：arp_rtdbmng 建共享段，本进程附着后写已知断面（点 1 有效、点 2 无效品质），
 * 用加速时钟从 23:50 跑 arp_hisstore 过午夜，核对 HTDAYSTORE_DATA 的统计、时间、曲线和整点值；
 * 再跑一次，核对是更新、不是重复插入。
 * 夹具全部是合成数据。返回 0 表示通过。
 */

#include "arp/core/service_launch.h"
#include "arp/hisstore/clock.h"
#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/day_record.h"
#include "arp/hisstore/memory_backend.h"
#include "arp/hisstore/recorder.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/hisstore/store_units.h"

#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/quality.h"

#include "arp/db/database.h"
#include "arp/operate/online_modify.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QIODevice>
#include <QList>
#include <QProcess>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>
#include <QTime>
#include <QtGlobal>

#include <cstdio>

namespace arp {
namespace hisstore {

namespace {

const char kProgramName[] = "arp_hisstore_check";
const char kVersionText[] = "arp_hisstore_check 1.0";
const char kNullMarker[] = "<NULL>";

/* 建库脚本 146 条（142 表 + 2 视图 + 2 索引），操作模块的合成夹具 16 条，历史存储登记 2 条。 */
const int kSchemaStatements = 146;
const int kOperateFixtureStatements = 16;
const int kHisstoreFixtureStatements = 4;

const int kDayCurveSlots = 288;
const int kHours = 24;

const int kStartTimeoutMs = 30000;

int fail(const QString &message) {
    std::fprintf(stderr, "%s: %s\n", kProgramName, message.toUtf8().constData());
    return 1;
}

void printUsage() {
    std::printf("用法: arp_hisstore_check <arp_rtdbmng> <arp_hisstore> <arp_db_sqlite 驱动路径>\n"
                "                         <01_schema.sql> <synthetic_fixture.sql>"
                " <hisstore_fixture.sql>\n"
                "      arp_hisstore_check --help | --version\n"
                "单元核对曲线编码和日统计，再起 arp_rtdbmng 与 arp_hisstore，核对 HTDAYSTORE_DATA。\n");
}

qint64 localMs(int year, int month, int day, int hour, int minute, int second) {
    return QDateTime(QDate(year, month, day), QTime(hour, minute, second)).toMSecsSinceEpoch();
}

bool expectTrue(bool ok, const char *label, QString *error) {
    if (ok) {
        return true;
    }
    *error = QString::fromUtf8("%1: 条件不成立").arg(QString::fromUtf8(label));
    return false;
}

bool expectNumber(double got, double want, const char *label, QString *error) {
    if (got == want) {
        return true;
    }
    *error = QString::fromUtf8("%1: 期望 %2，实际 %3")
                 .arg(QString::fromUtf8(label)).arg(want).arg(got);
    return false;
}

bool expectText(const QString &got, const QString &want, const char *label, QString *error) {
    if (got == want) {
        return true;
    }
    *error = QString::fromUtf8("%1: 期望 '%2'，实际 '%3'")
                 .arg(QString::fromUtf8(label), want, got);
    return false;
}

/* 库里的数值文本与期望值比较。 */
bool expectNumberText(const QString &got, double want, const char *label, QString *error) {
    bool ok = false;
    const double value = got.toDouble(&ok);
    if (!ok) {
        *error = QString::fromUtf8("%1: 不是数值 '%2'").arg(QString::fromUtf8(label), got);
        return false;
    }
    return expectNumber(value, want, label, error);
}

bool expectNull(const QString &got, const char *label, QString *error) {
    return expectText(got, QString::fromLatin1(kNullMarker), label, error);
}

bool expectMissingAll(const QList<double> &values, const char *label, QString *error) {
    for (int i = 0; i < values.size(); ++i) {
        if (!CurveCodec::isMissing(values.at(i))) {
            *error = QString::fromUtf8("%1: 第 %2 项应为缺数").arg(QString::fromUtf8(label))
                         .arg(i);
            return false;
        }
    }
    return true;
}

/* ---------- 单元核对：不起进程 ---------- */

bool checkCurveCodec(QString *error) {
    QList<double> values;
    values << 1.5 << CurveCodec::missingValue() << -2.25;
    const QByteArray blob = CurveCodec::encode(values);
    QList<double> decoded;
    if (!CurveCodec::decode(blob, &decoded) || decoded.size() != 3) {
        *error = QStringLiteral("曲线编码往返失败");
        return false;
    }
    if (!expectNumber(decoded.at(0), 1.5, "往返第 0 项", error)
        || !expectTrue(CurveCodec::isMissing(decoded.at(1)), "往返第 1 项应为缺数", error)
        || !expectNumber(decoded.at(2), -2.25, "往返第 2 项", error)) {
        return false;
    }
    QByteArray badMagic = blob;
    badMagic[0] = 0x00;
    QList<double> unused;
    if (CurveCodec::decode(badMagic, &unused)) {
        *error = QStringLiteral("魔数不对的曲线不应解码成功");
        return false;
    }
    if (CurveCodec::decode(blob.left(blob.size() - 1), &unused)) {
        *error = QStringLiteral("截断的曲线不应解码成功");
        return false;
    }
    if (CurveCodec::decode(blob + QByteArray(1, '\0'), &unused)) {
        *error = QStringLiteral("末尾多出字节的曲线不应解码成功");
        return false;
    }
    // HIS-03 / HIS-06：±Inf 一律按缺测处理，且编码拒绝超过 kMaxPoints 的输入。
    if (!expectTrue(CurveCodec::isMissing(qInf()) && CurveCodec::isMissing(-qInf()),
                    "±Inf 应按缺测识别", error)) {
        return false;
    }
    QList<double> infVals;
    infVals << qInf() << 5.0;
    QList<double> infDecoded;
    if (!CurveCodec::decode(CurveCodec::encode(infVals), &infDecoded)
        || !expectTrue(infDecoded.size() == 2 && CurveCodec::isMissing(infDecoded.at(0))
                           && infDecoded.at(1) == 5.0,
                       "编码时 ±Inf 归一化为缺测值", error)) {
        return false;
    }
    QList<double> oversized;
    oversized.reserve(CurveCodec::kMaxPoints + 1);
    for (int i = 0; i <= CurveCodec::kMaxPoints; ++i) {
        oversized.append(0.0);
    }
    if (!expectTrue(CurveCodec::encode(oversized).isEmpty(),
                    "超出 kMaxPoints 的曲线编码应返回空字节串", error)) {
        return false;
    }
    return true;
}

bool checkDayRecord(QString *error) {
    const qint64 dayStart = localMs(2026, 11, 9, 0, 0, 0);
    if (!expectTrue(DayRecord::dayStartOf(localMs(2026, 11, 9, 23, 50, 0)) == dayStart,
                    "日起点应为当天本地零点", error)) {
        return false;
    }
    DayRecord day(dayStart, 5);
    if (!expectTrue(day.slotCount() == kDayCurveSlots, "5 分钟周期应有 288 个时段", error)) {
        return false;
    }
    const qint64 slot286 = localMs(2026, 11, 9, 23, 50, 0);
    const qint64 slot287 = localMs(2026, 11, 9, 23, 55, 0);
    if (!day.addSample(slot286, 12.5, true)
        || !day.addSample(slot286 + 30000, 99.0, false)
        || !day.addSample(slot286 + 40000, 13.0, true)
        || !day.addSample(slot287, 10.0, true)
        || !expectTrue(!day.addSample(localMs(2026, 11, 10, 0, 0, 0), 1.0, true),
                       "次日采样不应进入本日", error)) {
        *error = QStringLiteral("采样应当成功");
        return false;
    }
    if (!expectNumber(day.slotValue(286), 12.5, "时段 286 取首次有效值", error)
        || !expectNumber(day.slotValue(287), 10.0, "时段 287", error)) {
        return false;
    }
    const DayStats stats = day.stats();
    if (!expectTrue(stats.hasValue, "应有统计值", error)
        || !expectNumber(stats.maxValue, 12.5, "最大值", error)
        || !expectTrue(stats.maxTimeMs == slot286, "最大值时间是时段起点", error)
        || !expectNumber(stats.minValue, 10.0, "最小值", error)
        || !expectTrue(stats.minTimeMs == slot287, "最小值时间是时段起点", error)
        || !expectNumber(stats.avgValue, 11.25, "平均值", error)
        || !expectNumber(stats.sumValue, 22.5, "累计值", error)) {
        return false;
    }
    QList<double> curve;
    QList<double> hourly;
    if (!CurveCodec::decode(day.curveBlob(), &curve) || curve.size() != kDayCurveSlots
        || !CurveCodec::decode(day.clockBlob(), &hourly) || hourly.size() != kHours) {
        *error = QStringLiteral("曲线或整点值编码不对");
        return false;
    }
    if (!expectNumber(hourly.at(23), 10.0, "23 点的整点值是该点最后一个有效时段", error)
        || !expectTrue(CurveCodec::isMissing(hourly.at(0)), "0 点没有采样应为缺数", error)) {
        return false;
    }
    QList<double> wrong;
    wrong << 1.0;
    return expectTrue(!day.restoreSlots(wrong), "点数不对的曲线不应恢复", error);
}

/* HIS-01 回归：分钟历史禁止非整分钟/零周期/不能整除一天的周期，且 DayRecord 与 segment_row 兜底不除零。 */
bool checkMinutePeriodBounds(QString *error) {
    const qint64 dayStart = localMs(2026, 11, 9, 0, 0, 0);
    const int invalidMinutes[] = {0, -5, 7, 1441};
    for (int i = 0; i < 4; ++i) {
        DayRecord invalidDay(dayStart, invalidMinutes[i]);
        if (!expectTrue(invalidDay.periodMinutes() == 0 && invalidDay.slotCount() == 0,
                        "非法分钟周期构造 DayRecord 应兜底为空时段", error)
            || !expectTrue(!invalidDay.addSample(dayStart, 1.0, true),
                           "非法周期的 DayRecord 采样应返回假", error)
            || !expectTrue(!invalidDay.restoreSlots(QList<double>()),
                           "非法周期的 DayRecord 恢复应返回假", error)) {
            return false;
        }
    }

    MemoryBackend memory;
    Recorder recorder(Clock::wall(), nullptr, &memory);
    const qint64 badPeriodsMs[] = {0, -60000, 30000, 90000, 7 * 60000, 86400000 * 2};
    for (int i = 0; i < 6; ++i) {
        StorePoint point;
        point.linkId = 100 + i;
        point.sigType = 1;
        point.sigId = 100 + i;
        point.periodMs = badPeriodsMs[i];
        QString addError;
        if (!expectTrue(!recorder.addPoint(point, &addError) && !addError.isEmpty(),
                        "Recorder 应拒绝 0ms/30s/90s/非整除分钟周期", error)) {
            return false;
        }
    }
    StorePoint oneMin;
    oneMin.linkId = 200;
    oneMin.sigType = 1;
    oneMin.sigId = 200;
    oneMin.periodMs = 60000;
    QString addError;
    if (!expectTrue(recorder.addPoint(oneMin, &addError), "Recorder 应接受 1 分钟周期", error)) {
        return false;
    }

    arp::db::Database dummyDb;
    RelationalBackend relational(&dummyDb);
    for (int i = 0; i < 6; ++i) {
        Segment badSeg;
        badSeg.linkId = 300 + i;
        badSeg.storeMode = kStoreMinute;
        badSeg.startMs = dayStart;
        badSeg.periodMs = badPeriodsMs[i];
        QString writeError;
        if (!expectTrue(!relational.writeSegment(badSeg, &writeError) && !writeError.isEmpty(),
                        "segment_row 应拒绝 0ms/30s/90s/非整除分钟段且不除零", error)) {
            return false;
        }
    }
    return true;
}

/* ---------- 进程核对 ---------- */

/* 实例名带进程号和随机后缀，多个 worktree 同时跑自检不撞名。 */
QString uniqueInstance() {
    return QStringLiteral("hischk%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
}

/*
 * 收尾停宿主。Linux 上被强制结束的宿主会留下 System V 段（下次同名建段才回收），
 * 所以先发 SIGTERM，让它自己释放段；Windows 的命名映射随进程结束由系统回收，直接结束。
 */
void stopHost(QProcess *host) {
#ifndef _WIN32
    host->terminate();
    if (host->waitForFinished(5000)) {
        return;
    }
#endif
    host->kill();
    host->waitForFinished(5000);
}

bool runToEnd(const QString &exe, const QStringList &args, QString *output, QString *error) {
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    QString launchProg;
    QStringList launchArgs;
    arp::core::resolveServiceLaunch(exe, args, &launchProg, &launchArgs);
    process.start(launchProg, launchArgs);
    if (!process.waitForStarted(kStartTimeoutMs)) {
        *error = QStringLiteral("无法启动 %1").arg(exe);
        return false;
    }
    if (!process.waitForFinished(kStartTimeoutMs)) {
        process.kill();
        process.waitForFinished(5000);
        *error = QStringLiteral("%1 超时未退出").arg(exe);
        return false;
    }
    *output = QString::fromUtf8(process.readAll());
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        *error = QStringLiteral("%1 退出码 %2: %3").arg(exe).arg(process.exitCode()).arg(*output);
        return false;
    }
    return true;
}

bool attachWithWait(const QString &instance, QString *error) {
    arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
    QElapsedTimer waited;
    waited.start();
    arp::rtdb::WriteStatus status = rtdb.attachShared(instance.toStdString());
    while (status == arp::rtdb::kNoSegment && waited.elapsed() < kStartTimeoutMs) {
        QThread::msleep(100);
        status = rtdb.attachShared(instance.toStdString());
    }
    if (status != arp::rtdb::kOk) {
        *error = QStringLiteral("附着实时库失败 status=%1").arg(static_cast<int>(status));
        return false;
    }
    return true;
}

bool writeSnapshots(QString *error) {
    arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
    arp::rtdb::AnalogValue valid;
    valid.YCSIGNALID = 1;
    valid.REALVALUE = 12.5;
    valid.STATUS = 0;
    valid.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    arp::rtdb::AnalogValue invalid;
    invalid.YCSIGNALID = 2;
    invalid.REALVALUE = 999.0;
    invalid.STATUS = scada::quality::Invalid;
    invalid.CURRENTTIMETAG = valid.CURRENTTIMETAG;
    if (rtdb.writeYc(valid) != arp::rtdb::kOk || rtdb.writeYc(invalid) != arp::rtdb::kOk) {
        *error = QStringLiteral("写入断面失败");
        return false;
    }
    arp::rtdb::PowerValue energy;
    energy.YMSIGNALID = 1;
    energy.REALVALUE = 1000.0;
    energy.STATUS = 0;
    energy.CURRENTTIMETAG = valid.CURRENTTIMETAG;
    if (rtdb.writePower(energy) != arp::rtdb::kOk) {
        *error = QStringLiteral("写入遥脉断面失败");
        return false;
    }
    return true;
}

/* 查询结果：NULL 写成 <NULL>，与空串区分。 */
int collectRow(void *userData, int columnCount, const char *const *columnNames,
               const char *const *values) {
    (void)columnNames;
    QList<QStringList> *rows = static_cast<QList<QStringList> *>(userData);
    if (columnCount <= 0 || values == nullptr) {
        return 0;
    }
    QStringList row;
    for (int i = 0; i < columnCount; ++i) {
        row << (values[i] == nullptr ? QString::fromLatin1(kNullMarker)
                                     : QString::fromUtf8(values[i]));
    }
    rows->append(row);
    return 0;
}

bool decodeHexCurve(const QString &hex, QList<double> *values, QString *error) {
    const QByteArray blob = QByteArray::fromHex(hex.toLatin1());
    if (!CurveCodec::decode(blob, values)) {
        *error = QStringLiteral("库里的曲线不是版本 1 格式");
        return false;
    }
    return true;
}

bool checkStoredRows(arp::db::Database &db, QString *error) {
    QList<QStringList> rows;
    const QString sql = QStringLiteral(
        "SELECT LINKID, YMD, MAXVALUE, MINVALUE, MAXTIME, MINTIME, AVGVALUE, SUMVALUE, "
        "PEAKVALUE, VALLEYVALUE, HEX(CLOCKVALUE), HEX(CURVEVALUE) "
        "FROM HTDAYSTORE_DATA ORDER BY LINKID, YMD");
    if (!db.query(sql, collectRow, &rows, error)) {
        return false;
    }
    if (!expectTrue(rows.size() == 8, "HTDAYSTORE_DATA 应有 8 行（分钟级 2 点 x 2 日，秒级 2 时段，遥脉 2 日）", error)) {
        QStringList keys;
        for (int i = 0; i < rows.size(); ++i) {
            keys << QStringLiteral("%1@%2").arg(rows.at(i).at(0), rows.at(i).at(1));
        }
        *error = QStringLiteral("HTDAYSTORE_DATA 行数 %1，期望 8: %2").arg(rows.size()).arg(keys.join(QStringLiteral(" ")));
        return false;
    }
    // 点 1，第一天：时段 286、287 有效，整点值 23 点。
    const QStringList day1 = rows.at(0);
    const QStringList day2 = rows.at(1);
    if (!expectText(day1.at(0), QStringLiteral("1"), "点 1 的 LINKID", error)
        || !expectText(day1.at(1), QStringLiteral("2026-11-09 00:00:00"), "第一天 YMD", error)
        || !expectNumberText(day1.at(2), 12.5, "第一天 MAXVALUE", error)
        || !expectNumberText(day1.at(3), 12.5, "第一天 MINVALUE", error)
        || !expectText(day1.at(4), QStringLiteral("2026-11-09 23:50:00"), "第一天 MAXTIME", error)
        || !expectText(day1.at(5), QStringLiteral("2026-11-09 23:50:00"), "第一天 MINTIME", error)
        || !expectNumberText(day1.at(6), 12.5, "第一天 AVGVALUE", error)
        || !expectNumberText(day1.at(7), 25.0, "第一天 SUMVALUE（两个有效时段）", error)) {
        return false;
    }
    QList<double> curve1;
    QList<double> clock1;
    if (!decodeHexCurve(day1.at(11), &curve1, error) || !decodeHexCurve(day1.at(10), &clock1, error)
        || !expectTrue(curve1.size() == kDayCurveSlots, "第一天曲线 288 点", error)
        || !expectTrue(clock1.size() == kHours, "第一天整点值 24 项", error)
        || !expectTrue(CurveCodec::isMissing(curve1.at(285)), "第一天 285 时段应为缺数", error)
        || !expectNumber(curve1.at(286), 12.5, "第一天 286 时段", error)
        || !expectNumber(curve1.at(287), 12.5, "第一天 287 时段", error)
        || !expectNumber(clock1.at(23), 12.5, "第一天 23 点整点值", error)
        || !expectTrue(CurveCodec::isMissing(clock1.at(0)), "第一天 0 点应为缺数", error)) {
        return false;
    }
    // 点 1，第二天：午夜后的时段 0、1 有效。统计的时段数由曲线决定。
    QList<double> curve2;
    QList<double> clock2;
    if (!decodeHexCurve(day2.at(11), &curve2, error) || !decodeHexCurve(day2.at(10), &clock2, error)
        || !expectText(day2.at(1), QStringLiteral("2026-11-10 00:00:00"), "第二天 YMD", error)
        || !expectNumberText(day2.at(2), 12.5, "第二天 MAXVALUE", error)
        || !expectText(day2.at(4), QStringLiteral("2026-11-10 00:00:00"), "第二天 MAXTIME", error)
        || !expectTrue(curve2.size() == kDayCurveSlots, "第二天曲线 288 点", error)
        || !expectNumber(curve2.at(0), 12.5, "第二天 0 时段", error)
        || !expectNumber(curve2.at(1), 12.5, "第二天 1 时段", error)
        || !expectTrue(CurveCodec::isMissing(curve2.at(200)), "第二天 200 时段应为缺数", error)
        || !expectNumber(clock2.at(0), 12.5, "第二天 0 点整点值", error)
        || !expectTrue(CurveCodec::isMissing(clock2.at(1)), "第二天 1 点应为缺数", error)) {
        return false;
    }
    int validSlots = 0;
    for (int i = 0; i < curve2.size(); ++i) {
        if (!CurveCodec::isMissing(curve2.at(i))) {
            ++validSlots;
        }
    }
    if (!expectNumberText(day2.at(7), 12.5 * validSlots, "第二天 SUMVALUE 等于有效时段之和", error)) {
        return false;
    }
    // 点 2 一直是无效品质：没有统计，曲线和整点值全是缺数，但两天都有行。
    for (int i = 2; i < 4; ++i) {
        const QStringList row = rows.at(i);
        QList<double> curve;
        QList<double> hourly;
        if (!expectText(row.at(0), QStringLiteral("2"), "点 2 的 LINKID", error)
            || !expectNull(row.at(2), "点 2 MAXVALUE", error)
            || !expectNull(row.at(4), "点 2 MAXTIME", error)
            || !expectNull(row.at(6), "点 2 AVGVALUE", error)
            || !expectNull(row.at(7), "点 2 SUMVALUE", error)
            || !decodeHexCurve(row.at(11), &curve, error)
            || !decodeHexCurve(row.at(10), &hourly, error)
            || !expectMissingAll(curve, "点 2 曲线", error)
            || !expectMissingAll(hourly, "点 2 整点值", error)) {
            return false;
        }
    }
    return true;
}

/* 秒级与遥脉：秒级段的变化点与整点统计，遥脉的整点表底与增量。 */
bool checkSecondAndPowerRows(arp::db::Database &db, QString *error) {
    QList<QStringList> rows;
    const QString sql = QStringLiteral(
        "SELECT LINKID, YMD, MAXVALUE, MAXTIME, AVGVALUE, HEX(CURVEVALUE), HEX(CLOCKVALUE), "
        "HEX(CLOCKMETER) FROM HTDAYSTORE_DATA WHERE LINKID IN (3, 4) ORDER BY LINKID, YMD");
    if (!db.query(sql, collectRow, &rows, error)) {
        return false;
    }
    if (rows.size() != 4) {
        *error = QStringLiteral("秒级与遥脉行数 %1，期望 4").arg(rows.size());
        return false;
    }
    const qint64 hour23 = localMs(2026, 11, 9, 23, 0, 0);
    const qint64 hour0 = localMs(2026, 11, 10, 0, 0, 0);
    const QStringList s1 = rows.at(0);
    const QStringList s2 = rows.at(1);
    if (!expectText(s1.at(1), QStringLiteral("2026-11-09 23:00:00"), "秒级第一段 YMD", error)
        || !expectNumberText(s1.at(2), 12.5, "秒级 23 点 MAXVALUE", error)
        || !expectNumberText(s1.at(4), 12.5, "秒级 23 点 AVGVALUE（有效时间内恒为 12.5）", error)) {
        return false;
    }
    QList<HistoryPoint> changes1;
    if (!CurveCodec::decodeChanges(QByteArray::fromHex(s1.at(5).toLatin1()), hour23, &changes1)
        || changes1.isEmpty()) {
        *error = QStringLiteral("秒级 23 点的变化点不是版本 2 或为空");
        return false;
    }
    if (!expectNumber(changes1.first().value, 12.5, "秒级 23 点第一个变化点的值", error)
        || !expectTrue(changes1.first().timeMs >= localMs(2026, 11, 9, 23, 50, 0)
                           && changes1.first().timeMs < localMs(2026, 11, 9, 23, 51, 0),
                       "秒级 23 点第一个变化点在 23:50 之后", error)) {
        return false;
    }
    QList<HistoryPoint> changes2;
    if (!expectText(s2.at(1), QStringLiteral("2026-11-10 00:00:00"), "秒级第二段 YMD", error)
        || !CurveCodec::decodeChanges(QByteArray::fromHex(s2.at(5).toLatin1()), hour0, &changes2)
        || changes2.isEmpty()
        || !expectTrue(changes2.first().timeMs == hour0, "秒级 0 点的承接点在整点", error)
        || !expectNumber(changes2.first().value, 12.5, "秒级 0 点承接值", error)
        || !expectNumberText(s2.at(2), 12.5, "秒级 0 点 MAXVALUE", error)) {
        return false;
    }
    /* 遥脉：整点表底（CLOCKMETER）23 点为 1000；增量（CLOCKVALUE）23 点无前值，为缺数。 */
    QList<double> meter1;
    QList<double> increment1;
    QList<double> meter2;
    if (!decodeHexCurve(rows.at(2).at(7), &meter1, error)
        || !decodeHexCurve(rows.at(2).at(6), &increment1, error)
        || !decodeHexCurve(rows.at(3).at(7), &meter2, error)
        || !expectTrue(meter1.size() == kHours && meter2.size() == kHours,
                       "遥脉整点表底 24 项", error)
        || !expectNumber(meter1.at(23), 1000.0, "遥脉 23 点表底", error)
        || !expectTrue(CurveCodec::isMissing(increment1.at(23)), "遥脉 23 点增量无前值为缺数", error)
        || !expectNumber(meter2.at(0), 1000.0, "遥脉第二天 0 点表底", error)) {
        return false;
    }
    return true;
}

bool checkRerunKeepsRows(arp::db::Database &db, QString *error) {
    QList<QStringList> rows;
    const QString countSql = QStringLiteral("SELECT COUNT(*) FROM HTDAYSTORE_DATA");
    if (!db.query(countSql, collectRow, &rows, error)) {
        return false;
    }
    if (!expectText(rows.at(0).at(0), QStringLiteral("8"), "重跑后行数不变", error)) {
        return false;
    }
    QList<QStringList> day1;
    const QString sql = QStringLiteral(
        "SELECT SUMVALUE, MAXTIME FROM HTDAYSTORE_DATA "
        "WHERE LINKID = 1 AND YMD = '2026-11-09 00:00:00'");
    if (!db.query(sql, collectRow, &day1, error) || day1.size() != 1) {
        *error = QStringLiteral("重跑后读第一天失败: %1").arg(*error);
        return false;
    }
    return expectNumberText(day1.at(0).at(0), 25.0, "重跑后第一天 SUMVALUE", error)
        && expectText(day1.at(0).at(1), QStringLiteral("2026-11-09 23:50:00"),
                      "重跑后 MAXTIME", error);
}

/*
 * 清理：插入一行过期的秒级（2020 年）和一行过期的分钟级，秒级保留 1 天后重跑。
 * 过期的秒级行必须被删，分钟级缺省不清理，必须保留，2026 年的正常行也保留。
 */
bool checkPurgeRun(arp::db::Database &db, const QString &hisstoreExe, const QStringList &hisArgs,
                   QString *error) {
    const QString insert = QStringLiteral(
        "INSERT INTO \"HTDAYSTORE_DATA\" (\"ID\", \"LINKID\", \"YMD\", \"CURVEVALUE\") "
        "VALUES (?, ?, ?, ?)");
    for (int link = 3; link <= 4; ++link) {
        QList<DbParam> params;
        params << DbParam::integerParam(link) << DbParam::integerParam(link)
               << DbParam::text(QStringLiteral("2020-01-01 00:00:00"))
               << DbParam::bytes(QByteArray());
        if (!db.execParams(insert, params, error)) {
            return false;
        }
    }
    const QStringList args = QStringList() << hisArgs.mid(0, 12)
                                           << QStringLiteral("--second-retention-days")
                                           << QStringLiteral("1")
                                           << QStringLiteral("--run-for-ms")
                                           << QStringLiteral("300");
    QString output;
    if (!runToEnd(hisstoreExe, args, &output, error)) {
        return false;
    }
    QList<QStringList> rows;
    if (!db.query(QStringLiteral("SELECT COUNT(*) FROM HTDAYSTORE_DATA WHERE LINKID = 3 AND YMD < '2026-01-01 00:00:00'"),
                  collectRow, &rows, error)
        || !expectText(rows.at(0).at(0), QStringLiteral("0"), "过期秒级行已删", error)) {
        return false;
    }
    rows.clear();
    if (!db.query(QStringLiteral("SELECT COUNT(*) FROM HTDAYSTORE_DATA WHERE LINKID = 4 AND YMD = '2020-01-01 00:00:00'"),
                  collectRow, &rows, error)
        || !expectText(rows.at(0).at(0), QStringLiteral("1"), "分钟级缺省不清理，过期行保留", error)) {
        return false;
    }
    rows.clear();
    if (!db.query(QStringLiteral("SELECT COUNT(*) FROM HTDAYSTORE_DATA"), collectRow, &rows, error)
        || !expectText(rows.at(0).at(0), QStringLiteral("9"), "清理后总行数 9", error)) {
        return false;
    }
    return true;
}

/*
 * SEAM-03 / CFG-04 回归：运行中的 arp_hisstore 通过 ConfigWatch 监听 HTDAYSTORE、SYSINFOTABLE、
 * RTANALOG/RTDIGITAL/RTPOWER 的在线修改：
 * 1) 修改无关表（如 PICFILEINFO）不触发重载；
 * 2) 在线新增遥测与 HTDAYSTORE 登记后无需重启即热重载并采样落盘，且原有登记的样本不丢失；
 * 3) 在线修改 SYSINFOTABLE 同样触发 ConfigWatch 重载。
 */
bool checkLiveConfigReload(const QString &instance, const QString &hisstoreExe,
                           const QString &driverPath, const QString &schemaPath,
                           const QString &operateFixture, const QString &hisstoreFixture,
                           const QString &tempPath, QString *error) {
    const QString reloadDbPath = QDir(tempPath).filePath(QStringLiteral("hisstore_reload.sqlite"));
    const QString reloadIniPath = QDir(tempPath).filePath(QStringLiteral("hisstore_reload.ini"));
    QFile reloadIni(reloadIniPath);
    if (!reloadIni.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入热重载自检配置");
        return false;
    }
    reloadIni.write(
        QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
            .arg(driverPath, reloadDbPath)
            .toUtf8());
    reloadIni.close();

    arp::db::Database reloadDb;
    int stmts = 0;
    if (!reloadDb.loadFromIni(reloadIniPath, error) || !reloadDb.open(error)
        || !reloadDb.execScript(schemaPath, &stmts, error)
        || !reloadDb.execScript(operateFixture, &stmts, error)
        || !reloadDb.execScript(hisstoreFixture, &stmts, error)) {
        return false;
    }

    arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
    rtdb.publishNodeRole(arp::rtdb::NodeRoleMaster, 4u, arp::rtdb::RtdbMng::monotonicNowMs(),
                         false);
    rtdb.publishConfigVersion(0);
    arp::rtdb::AnalogValue extraSample;
    extraSample.YCSIGNALID = 3;
    extraSample.REALVALUE = 37.5;
    extraSample.STATUS = 0;
    extraSample.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    if (rtdb.writeYc(extraSample) != arp::rtdb::kOk) {
        reloadDb.close();
        *error = QStringLiteral("写入热重载新增遥测断面失败");
        return false;
    }

    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    QString launchProg;
    QStringList launchArgs;
    const QStringList rawArgs = QStringList()
        << QStringLiteral("--instance") << instance
        << QStringLiteral("--db-config") << reloadIniPath
        << QStringLiteral("--tick-ms") << QStringLiteral("50")
        << QStringLiteral("--flush-ms") << QStringLiteral("200")
        << QStringLiteral("--second-flush-ms") << QStringLiteral("200")
        << QStringLiteral("--clock-start-ms")
        << QString::number(localMs(2026, 11, 9, 23, 50, 0))
        << QStringLiteral("--clock-scale") << QStringLiteral("100")
        << QStringLiteral("--run-for-ms") << QStringLiteral("15000");
    arp::core::resolveServiceLaunch(hisstoreExe, rawArgs, &launchProg, &launchArgs);
    proc.start(launchProg, launchArgs);

    QByteArray logBuf;
    QElapsedTimer waitReady;
    waitReady.start();
    while (!logBuf.contains("ARP_READY") && waitReady.elapsed() < 10000) {
        proc.waitForReadyRead(50);
        logBuf += proc.readAllStandardOutput();
    }
    if (!logBuf.contains("ARP_READY")) {
        proc.kill();
        proc.waitForFinished(3000);
        reloadDb.close();
        *error = QStringLiteral("热重载测试中 arp_hisstore 未就绪");
        return false;
    }

    // 1. 修改无关表 PICFILEINFO：不应触发 arp_hisstore 重载。
    arp::operate::OnlineModifyLog modLog(&reloadDb);
    arp::operate::OnlineModifyRequest unrelatedReq;
    unrelatedReq.summary = QStringLiteral("unrelated picture edit");
    unrelatedReq.modifyUser = QStringLiteral("check");
    unrelatedReq.saveUser = QStringLiteral("check");
    unrelatedReq.changes.append(
        arp::operate::OnlineModifyChange::update(QStringLiteral("PICFILEINFO"), 1));
    qint64 ver = 0;
    if (!modLog.commit(unrelatedReq, &ver, error) || ver != 1) {
        proc.kill();
        proc.waitForFinished(3000);
        reloadDb.close();
        return false;
    }
    rtdb.publishConfigVersion(ver);
    QThread::msleep(200);
    proc.waitForReadyRead(50);
    logBuf += proc.readAllStandardOutput();
    if (logBuf.contains("arp_hisstore reloaded")) {
        proc.kill();
        proc.waitForFinished(3000);
        reloadDb.close();
        *error = QStringLiteral("修改无关表 PICFILEINFO 不应触发 arp_hisstore 重载");
        return false;
    }

    // 2. 在线新增 HTDAYSTORE(ID=5, SIGTYPE=1, SIGID=3, STOREMODE=2, STOREPERIOD=1) 与 RTANALOG。
    arp::operate::OnlineModifyRequest addReq;
    addReq.summary = QStringLiteral("add daystore point 5");
    addReq.modifyUser = QStringLiteral("check");
    addReq.saveUser = QStringLiteral("check");
    addReq.changes.append(arp::operate::OnlineModifyChange::insert(QStringLiteral("RTANALOG"), 3));
    addReq.changes.append(
        arp::operate::OnlineModifyChange::insert(QStringLiteral("HTDAYSTORE"), 5));
    const bool committedAdd = modLog.commit(
        addReq,
        [&reloadDb](QString *why) {
            return reloadDb.exec(
                QStringLiteral("INSERT INTO \"HTDAYSTORE\" (\"ID\", \"SIGTYPE\", \"SIGID\", "
                               "\"STOREMODE\", \"STOREPERIOD\") VALUES (5, 1, 3, 2, 1)"),
                why);
        },
        &ver, error);
    if (!committedAdd || ver != 2) {
        proc.kill();
        proc.waitForFinished(3000);
        reloadDb.close();
        return false;
    }
    rtdb.publishConfigVersion(ver);

    QElapsedTimer waitReload;
    waitReload.start();
    qint64 link5Rows = 0;
    qint64 link1Rows = 0;
    while (waitReload.elapsed() < 5000) {
        proc.waitForReadyRead(50);
        logBuf += proc.readAllStandardOutput();
        QList<DbRow> r5;
        QList<DbRow> r1;
        if (reloadDb.queryRows(
                QStringLiteral("SELECT COUNT(*) FROM \"HTDAYSTORE_DATA\" WHERE \"LINKID\" = 5"),
                QList<DbParam>(), &r5, error)
            && !r5.isEmpty() && !r5.first().isEmpty()) {
            link5Rows = r5.first().first().toInteger(0);
        }
        if (reloadDb.queryRows(
                QStringLiteral("SELECT COUNT(*) FROM \"HTDAYSTORE_DATA\" WHERE \"LINKID\" = 1"),
                QList<DbParam>(), &r1, error)
            && !r1.isEmpty() && !r1.first().isEmpty()) {
            link1Rows = r1.first().first().toInteger(0);
        }
        if (logBuf.contains("arp_hisstore reloaded points=5") && link5Rows >= 1 && link1Rows >= 1) {
            break;
        }
        QThread::msleep(50);
    }
    if (!logBuf.contains("arp_hisstore reloaded points=5") || link5Rows < 1 || link1Rows < 1) {
        proc.kill();
        proc.waitForFinished(3000);
        reloadDb.close();
        *error = QStringLiteral("在线新增 HTDAYSTORE 后未热重载或未写出 LINKID=5（link5=%1 link1=%2 log=%3）")
                     .arg(link5Rows)
                     .arg(link1Rows)
                     .arg(QString::fromUtf8(logBuf));
        return false;
    }

    // 3. 在线修改 SYSINFOTABLE：同样命中订阅并完成二次重载。
    arp::operate::OnlineModifyRequest sysReq;
    sysReq.summary = QStringLiteral("update sysinfotable");
    sysReq.modifyUser = QStringLiteral("check");
    sysReq.saveUser = QStringLiteral("check");
    sysReq.changes.append(
        arp::operate::OnlineModifyChange::update(QStringLiteral("SYSINFOTABLE"), 1));
    if (!modLog.commit(sysReq, &ver, error) || ver != 3) {
        proc.kill();
        proc.waitForFinished(3000);
        reloadDb.close();
        return false;
    }
    const int beforePos = logBuf.size();
    rtdb.publishConfigVersion(ver);
    waitReload.restart();
    while (waitReload.elapsed() < 4000) {
        proc.waitForReadyRead(50);
        logBuf += proc.readAllStandardOutput();
        if (logBuf.mid(beforePos).contains("arp_hisstore reloaded points=5")) {
            break;
        }
    }
    proc.kill();
    proc.waitForFinished(3000);
    reloadDb.close();
    if (!logBuf.mid(beforePos).contains("arp_hisstore reloaded points=5")) {
        *error = QStringLiteral("修改 SYSINFOTABLE 后 arp_hisstore 未触发重载");
        return false;
    }
    return true;
}

int runProcessChecks(const QString &rtdbExe, const QString &hisstoreExe, const QString &driverPath,
                     const QString &schemaPath, const QString &operateFixture,
                     const QString &hisstoreFixture) {
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        return fail(QStringLiteral("无法创建临时目录"));
    }
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("hisstore.sqlite"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("hisstore.ini"));
    QString body = QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                       .arg(driverPath, dbPath);
    QFile iniFile(iniPath);
    if (!iniFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return fail(QStringLiteral("无法写入临时配置"));
    }
    iniFile.write(body.toUtf8());
    iniFile.close();

    arp::db::Database db;
    QString error;
    int statements = 0;
    if (!db.loadFromIni(iniPath, &error) || !db.open(&error)
        || !db.execScript(schemaPath, &statements, &error) || statements != kSchemaStatements
        || !db.execScript(operateFixture, &statements, &error)
        || statements != kOperateFixtureStatements
        || !db.execScript(hisstoreFixture, &statements, &error)
        || statements != kHisstoreFixtureStatements) {
        return fail(QStringLiteral("建库或夹具失败: %1").arg(error));
    }
    db.close();

    const QString instance = uniqueInstance();
    QProcess rtdbProcess;
    QString rtdbProg;
    QStringList rtdbArgs;
    arp::core::resolveServiceLaunch(rtdbExe,
                                    QStringList() << QStringLiteral("--instance") << instance
                                                  << QStringLiteral("--analog")
                                                  << QStringLiteral("16")
                                                  << QStringLiteral("--digital")
                                                  << QStringLiteral("16")
                                                  << QStringLiteral("--power")
                                                  << QStringLiteral("8")
                                                  << QStringLiteral("--run-for-ms")
                                                  << QStringLiteral("120000"),
                                    &rtdbProg, &rtdbArgs);
    rtdbProcess.start(rtdbProg, rtdbArgs);
    if (!rtdbProcess.waitForStarted(kStartTimeoutMs)) {
        return fail(QStringLiteral("无法启动 %1").arg(rtdbExe));
    }
    int code = 0;
    if (!attachWithWait(instance, &error) || !writeSnapshots(&error)) {
        code = fail(error);
    } else {
        const QStringList hisArgs = QStringList()
            << QStringLiteral("--instance") << instance
            << QStringLiteral("--db-config") << iniPath
            << QStringLiteral("--tick-ms") << QStringLiteral("50")
            << QStringLiteral("--flush-ms") << QStringLiteral("1000")
            << QStringLiteral("--clock-start-ms")
            << QString::number(localMs(2026, 11, 9, 23, 50, 0))
            << QStringLiteral("--clock-scale") << QStringLiteral("1000")
            << QStringLiteral("--run-for-ms") << QStringLiteral("2000");
        QString output;
        if (!runToEnd(hisstoreExe, hisArgs, &output, &error)) {
            code = fail(error);
        } else if (!output.split(QLatin1Char('\n')).contains(QStringLiteral("ARP_READY"))
                   && !output.split(QLatin1Char('\n')).contains(QStringLiteral("ARP_READY\r"))) {
            code = fail(QStringLiteral("进程输出里没有 ARP_READY 行: %1").arg(output));
        } else if (!db.loadFromIni(iniPath, &error) || !db.open(&error)) {
            code = fail(error);
        } else if (!checkStoredRows(db, &error) || !checkSecondAndPowerRows(db, &error)) {
            code = fail(error);
        } else {
            // 重跑同一段：应当更新已有行，不再插入。
            const QStringList rerunArgs = QStringList()
                << hisArgs.mid(0, 12)
                << QStringLiteral("--run-for-ms") << QStringLiteral("500");
            QString rerunOutput;
            if (!runToEnd(hisstoreExe, rerunArgs, &rerunOutput, &error)) {
                code = fail(error);
            } else if (!checkRerunKeepsRows(db, &error)) {
                code = fail(error);
            } else if (!checkPurgeRun(db, hisstoreExe, hisArgs, &error)) {
                code = fail(error);
            } else {
                // 双机备机静默核对：段头处于冗余备机态时，--redundant 模式不写库也不清理。
                const QString standbyDbPath =
                    QDir(tempDir.path()).filePath(QStringLiteral("hisstore_standby.sqlite"));
                const QString standbyIniPath =
                    QDir(tempDir.path()).filePath(QStringLiteral("hisstore_standby.ini"));
                QFile standbyIni(standbyIniPath);
                if (!standbyIni.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    code = fail(QStringLiteral("无法写入备机临时配置"));
                } else {
                    standbyIni.write(
                        QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                            .arg(driverPath, standbyDbPath)
                            .toUtf8());
                    standbyIni.close();
                    arp::db::Database standbyDb;
                    int stmts = 0;
                    if (!standbyDb.loadFromIni(standbyIniPath, &error) || !standbyDb.open(&error)
                        || !standbyDb.execScript(schemaPath, &stmts, &error)
                        || !standbyDb.execScript(operateFixture, &stmts, &error)
                        || !standbyDb.execScript(hisstoreFixture, &stmts, &error)) {
                        code = fail(QStringLiteral("备机库初始化失败: %1").arg(error));
                    } else {
                        standbyDb.close();
                        arp::rtdb::RtdbMng::instance().publishNodeRole(
                            arp::rtdb::NodeRoleStandby, 1u,
                            arp::rtdb::RtdbMng::monotonicNowMs(), true);
                        const QStringList standbyArgs = QStringList()
                            << QStringLiteral("--instance") << instance
                            << QStringLiteral("--db-config") << standbyIniPath
                            << QStringLiteral("--tick-ms") << QStringLiteral("50")
                            << QStringLiteral("--flush-ms") << QStringLiteral("100")
                            << QStringLiteral("--second-flush-ms") << QStringLiteral("100")
                            << QStringLiteral("--clock-start-ms")
                            << QString::number(localMs(2026, 11, 9, 23, 50, 0))
                            << QStringLiteral("--clock-scale") << QStringLiteral("1000")
                            << QStringLiteral("--redundant")
                            << QStringLiteral("--run-for-ms") << QStringLiteral("400");
                        QString standbyOut;
                        QList<DbRow> countRows;
                        if (!runToEnd(hisstoreExe, standbyArgs, &standbyOut, &error)) {
                            code = fail(QStringLiteral("备机历史存储运行失败: %1").arg(error));
                        } else if (!standbyDb.loadFromIni(standbyIniPath, &error)
                                   || !standbyDb.open(&error)
                                   || !standbyDb.queryRows(
                                       QStringLiteral("SELECT COUNT(*) FROM \"HTDAYSTORE_DATA\""),
                                       QList<DbParam>(), &countRows, &error)) {
                            code = fail(QStringLiteral("查询备机历史表失败: %1").arg(error));
                        } else if (countRows.isEmpty() || countRows.first().isEmpty()
                                   || countRows.first().first().toInteger(-1) != 0) {
                            code = fail(QStringLiteral("双机备机不应写入 HTDAYSTORE_DATA"));
                        }
                        standbyDb.close();
                    }
                }
                // P2-4 回归：双机主机采样后在周期刷盘尚未到期前降为备机，必须在静默前立刻刷盘，防止内存样本丢失。
                if (code == 0) {
                    const QString demoteDbPath =
                        QDir(tempDir.path()).filePath(QStringLiteral("hisstore_demote.sqlite"));
                    const QString demoteIniPath =
                        QDir(tempDir.path()).filePath(QStringLiteral("hisstore_demote.ini"));
                    QFile demoteIni(demoteIniPath);
                    if (!demoteIni.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                        code = fail(QStringLiteral("无法写入降备刷盘临时配置"));
                    } else {
                        demoteIni.write(
                            QStringLiteral(
                                "driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                                .arg(driverPath, demoteDbPath)
                                .toUtf8());
                        demoteIni.close();
                        arp::db::Database demoteDb;
                        int stmts = 0;
                        if (!demoteDb.loadFromIni(demoteIniPath, &error) || !demoteDb.open(&error)
                            || !demoteDb.execScript(schemaPath, &stmts, &error)
                            || !demoteDb.execScript(operateFixture, &stmts, &error)
                            || !demoteDb.execScript(hisstoreFixture, &stmts, &error)) {
                            code = fail(QStringLiteral("降备库初始化失败: %1").arg(error));
                        } else {
                            demoteDb.close();
                            arp::rtdb::RtdbMng::instance().publishNodeRole(
                                arp::rtdb::NodeRoleMaster, 2u,
                                arp::rtdb::RtdbMng::monotonicNowMs(), true);
                            QProcess demoteProc;
                            demoteProc.setProcessChannelMode(QProcess::MergedChannels);
                            QString demoteProg;
                            QStringList demoteLaunchArgs;
                            const QStringList rawDemoteArgs = QStringList()
                                << QStringLiteral("--instance") << instance
                                << QStringLiteral("--db-config") << demoteIniPath
                                << QStringLiteral("--tick-ms") << QStringLiteral("50")
                                << QStringLiteral("--flush-ms") << QStringLiteral("60000")
                                << QStringLiteral("--second-flush-ms") << QStringLiteral("60000")
                                << QStringLiteral("--clock-start-ms")
                                << QString::number(localMs(2026, 11, 9, 23, 50, 0))
                                << QStringLiteral("--clock-scale") << QStringLiteral("100")
                                << QStringLiteral("--redundant")
                                << QStringLiteral("--run-for-ms") << QStringLiteral("15000");
                            arp::core::resolveServiceLaunch(hisstoreExe, rawDemoteArgs, &demoteProg,
                                                            &demoteLaunchArgs);
                            demoteProc.start(demoteProg, demoteLaunchArgs);
                            QByteArray readyOut;
                            QElapsedTimer readyWait;
                            readyWait.start();
                            while (!readyOut.contains("ARP_READY") && readyWait.elapsed() < 10000) {
                                demoteProc.waitForReadyRead(50);
                                readyOut += demoteProc.readAllStandardOutput();
                            }
                            if (!readyOut.contains("ARP_READY")) {
                                code = fail(QStringLiteral("降备刷盘测试中 arp_hisstore 未就绪"));
                            } else {
                                // 保持主机身份采样约 250ms（远小于 60s 刷盘间隔），然后立即切备。
                                QThread::msleep(250);
                                arp::rtdb::RtdbMng::instance().publishNodeRole(
                                    arp::rtdb::NodeRoleStandby, 3u,
                                    arp::rtdb::RtdbMng::monotonicNowMs(), true);
                                // 进程仍在运行且周期刷盘未到：轮询验证降备瞬间已落盘。
                                QElapsedTimer flushWait;
                                flushWait.start();
                                qint64 flushedRows = 0;
                                while (flushWait.elapsed() < 4000) {
                                    QList<DbRow> rows;
                                    if (demoteDb.loadFromIni(demoteIniPath, &error)
                                        && demoteDb.open(&error)) {
                                        if (demoteDb.queryRows(
                                                QStringLiteral(
                                                    "SELECT COUNT(*) FROM \"HTDAYSTORE_DATA\""),
                                                QList<DbParam>(), &rows, &error)
                                            && !rows.isEmpty() && !rows.first().isEmpty()) {
                                            flushedRows = rows.first().first().toInteger(0);
                                        }
                                        demoteDb.close();
                                    }
                                    if (flushedRows >= 4) {
                                        break;
                                    }
                                    QThread::msleep(50);
                                }
                                if (flushedRows < 4) {
                                    code = fail(QStringLiteral(
                                        "主机降备前未立即刷盘，当前 HTDAYSTORE_DATA 行数=%1")
                                                    .arg(flushedRows));
                                }
                            }
                            demoteProc.kill();
                            demoteProc.waitForFinished(3000);
                        }
                    }
                }
                if (code == 0
                    && !checkLiveConfigReload(instance, hisstoreExe, driverPath, schemaPath,
                                              operateFixture, hisstoreFixture, tempDir.path(),
                                              &error)) {
                    code = fail(error);
                }
            }
        }
        db.close();
    }
    arp::rtdb::RtdbMng::instance().close();
    stopHost(&rtdbProcess);
    return code;
}

int runHisstoreCheck(const QStringList &args) {
    if (args.size() != 7) {
        return fail(QStringLiteral("参数个数不对，用 --help 查看用法"));
    }
    const QString rtdbExe = args.at(1);
    const QString hisstoreExe = args.at(2);
    const QString driverPath = args.at(3);
    const QString schemaPath = args.at(4);
    const QString operateFixture = args.at(5);
    const QString hisstoreFixture = args.at(6);

    QString error;
    if (!checkCurveCodec(&error) || !checkDayRecord(&error)
        || !checkMinutePeriodBounds(&error)) {
        return fail(error);
    }
    const int code = runProcessChecks(rtdbExe, hisstoreExe, driverPath, schemaPath,
                                      operateFixture, hisstoreFixture);
    if (code != 0) {
        return code;
    }
    std::printf("arp_hisstore_check ok\n");
    return 0;
}

} // namespace

/* 命令行入口的逻辑。--help、--version 输出到 stdout 并返回 0。 */
int runHisstoreCheckMain(const QStringList &args) {
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--help")) {
            printUsage();
            return 0;
        }
        if (args.at(i) == QLatin1String("--version")) {
            std::printf("%s\n", kVersionText);
            return 0;
        }
    }
    return runHisstoreCheck(args);
}

} // namespace hisstore
} // namespace arp

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    return arp::hisstore::runHisstoreCheckMain(QCoreApplication::arguments());
}
