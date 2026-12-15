/*
 * arp_report_run_check：报表运行读真历史的自检。
 * 在临时 SQLite 库里登记 HTDAYSTORE，用 hisstore 的 RelationalBackend 写入已知曲线
 * （与 arp_hisstore 写库同一条路径，CURVEVALUE 是 CurveCodec 编码），再运行日报、月报、年报，
 * 逐格核对：时刻值、最大、最小、时间加权平均、遥脉电量、遥测积分、附加偏移、秒级登记、
 * 按 SIGID 找登记、缺数与无效品质、没有登记、晚于「现在」的时段为空、月报超出本月的日子为空、
 * 公式引用信号单元格、没有数据库时的提示。合成数据，日期取 2026 年 1 月（不跨夏令时）。
 * --bench：20 个遥测分钟级一年，打印日报、月报、年报的运行耗时。
 */

#include "arp/core/cli.h"
#include "arp/db/database.h"
#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/hisstore/store_units.h"
#include "arp/report/constants.h"
#include "arp/report/document.h"
#include "arp/report/period.h"
#include "arp/report/run_engine.h"
#include "arp/scada/quality.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTime>

#include <cmath>
#include <cstdio>

namespace {

using arp::hisstore::HistoryPoint;
using arp::hisstore::Segment;
using arp::report::Cell;
using arp::report::Document;
using arp::report::RunEngine;

const char kProgram[] = "arp_report_run_check";
const qint64 kMsPerHour = 3600000;

/* 登记：1 遥测分钟级，2 同一点秒级，3 遥脉分钟级，4 遥测没有数据，5 遥脉分钟级（11 日 12 时换表）。 */
const qint64 kLinkMinute = 1;
const qint64 kLinkSecond = 2;
const qint64 kLinkEnergy = 3;
const qint64 kLinkEmpty = 4;
const qint64 kLinkReplaced = 5;

int g_failures = 0;
int g_checks = 0;

QTextStream &errorStream()
{
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

void expect(bool condition, const QString &what)
{
    ++g_checks;
    if (!condition) {
        errorStream() << kProgram << QStringLiteral(": 失败：") << what << "\n";
        errorStream().flush();
        ++g_failures;
    }
}

qint64 msAt(int day, int hour, int minute = 0)
{
    return QDateTime(QDate(2026, 1, day), QTime(hour, minute)).toMSecsSinceEpoch();
}

bool buildDatabase(const QString &driver, const QString &schema, const QString &dir,
                   arp::db::Database *db, QString *error)
{
    const QString ini = dir + QStringLiteral("/run.ini");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, dir + QStringLiteral("/run.sqlite"))
                   .toUtf8());
    file.close();
    int statements = 0;
    if (!db->loadFromIni(ini, error) || !db->open(error) || !db->execScript(schema, &statements, error)) {
        return false;
    }
    const char *rows[] = {
        "(1, 1, 11, '测试遥测', 1, 60, '测试站', '测试间隔', '测试设备')",
        "(2, 1, 11, '测试遥测秒级', 2, 1, '测试站', '测试间隔', '测试设备')",
        "(3, 3, 21, '测试遥脉', 1, 60, '测试站', '测试间隔', '测试设备')",
        "(4, 1, 12, '测试遥测无数据', 1, 60, '测试站', '测试间隔', '测试设备')",
        "(5, 3, 22, '测试换表遥脉', 1, 60, '测试站', '测试间隔', '测试设备')",
    };
    for (int i = 0; i < 5; ++i) {
        if (!db->exec(QStringLiteral("INSERT INTO HTDAYSTORE (ID, SIGTYPE, SIGID, SIGNAME, STOREMODE, "
                                     "STOREPERIOD, SITENAME, BAYNAME, EQUIPNAME) VALUES ")
                          + QString::fromUtf8(rows[i]),
                      error)) {
            return false;
        }
    }
    return true;
}

/* 遥测分钟级：1 月 d 日 h 时的值是 d*100 + h；11 日 5 时缺数（品质无效）。 */
double analogValue(int day, int hour)
{
    return day * 100.0 + hour;
}

/* 遥脉表底：从 10 日 0 时的 5000 起，每小时加 10。 */
double meterReading(int day, int hour)
{
    return 5000.0 + ((day - 10) * 24 + hour) * 10.0;
}

/* 换表的遥脉：11 日 12 时前表底 7000 + 10·(从 11 日 0 时起的小时数)，12 时换新表从 0 起每小时加 10。 */
double replacedReading(int day, int hour)
{
    const int hours = (day - 11) * 24 + hour;
    return hours < 12 ? 7000.0 + hours * 10.0 : (hours - 12) * 10.0;
}

bool writeHistory(arp::hisstore::HistoryBackend *backend, QString *error)
{
    for (int day = 10; day <= 12; ++day) {
        Segment analog;
        analog.linkId = kLinkMinute;
        analog.storeMode = arp::hisstore::kStoreMinute;
        analog.startMs = msAt(day, 0);
        analog.periodMs = kMsPerHour;
        Segment energy = analog;
        energy.linkId = kLinkEnergy;
        energy.energy = true;
        Segment replaced = energy;
        replaced.linkId = kLinkReplaced;
        for (int hour = 0; hour < 24; ++hour) {
            const qint64 at = msAt(day, hour);
            if (day == 11 && hour == 5) {
                analog.points.append(HistoryPoint(at, arp::hisstore::CurveCodec::missingValue(),
                                                  arp::scada::quality::Invalid));
            } else {
                analog.points.append(HistoryPoint(at, analogValue(day, hour), 0));
            }
            energy.points.append(HistoryPoint(at, meterReading(day, hour), 0));
            replaced.points.append(HistoryPoint(at, replacedReading(day, hour), 0));
        }
        if (!backend->writeSegment(analog, error) || !backend->writeSegment(energy, error)
            || !backend->writeSegment(replaced, error)) {
            return false;
        }
    }
    /* 秒级：11 日 0 时段 00:00 为 1、00:30 变 3；1 时段承接 3。 */
    Segment hour0;
    hour0.linkId = kLinkSecond;
    hour0.storeMode = arp::hisstore::kStoreSecond;
    hour0.startMs = msAt(11, 0);
    hour0.points << HistoryPoint(msAt(11, 0), 1.0, 0) << HistoryPoint(msAt(11, 0, 30), 3.0, 0);
    Segment hour1 = hour0;
    hour1.startMs = msAt(11, 1);
    hour1.points.clear();
    hour1.points << HistoryPoint(msAt(11, 1), 3.0, 0);
    return backend->writeSegment(hour0, error) && backend->writeSegment(hour1, error);
}

Cell &signal(Document *doc, int row, int col, qint64 linkId, int valueType, int decimals)
{
    Cell &cell = doc->cellAt(row, col);
    cell.cellType = arp::report::kCellTypeSignal;
    cell.linkId = linkId;
    cell.valueType = valueType;
    cell.decimalPlaces = decimals;
    return cell;
}

QString shown(const Document &doc, int row, int col)
{
    return doc.cellAt(row, col).runDisplay();
}

void expectShown(const Document &doc, int row, int col, const QString &expected, const QString &what)
{
    const QString actual = shown(doc, row, col);
    expect(actual == expected, QStringLiteral("%1：%2 应为 %3，实际 %4 %5")
                                   .arg(what, doc.cellAt(row, col).cellKey(), expected, actual,
                                        doc.cellAt(row, col).runMessage));
}

/* 日报，时间轴纵向：A2..A26 是 0～24 时，第 27 行是整天的汇总。 */
Document dailyDocument()
{
    using namespace arp::report;
    Document doc;
    doc.meta().REPORTNAME = QStringLiteral("运行日报");
    doc.meta().REPORTTYPE = kReportTypeDaily;
    doc.setTimeAxisOrientation(kTimeAxisVertical);
    doc.resize(28, 8);
    doc.cellAt(0, 0).text = QStringLiteral("时间");
    for (int hour = 0; hour <= 24; ++hour) {
        Cell &time = doc.cellAt(1 + hour, 0);
        time.cellType = kCellTypeTimeLabel;
        time.offsetTime = hour;
        signal(&doc, 1 + hour, 1, kLinkMinute, kValueTypeRealtime, 0);
        signal(&doc, 1 + hour, 2, kLinkEnergy, kValueTypeSum, 0);
        Cell &bySignal = signal(&doc, 1 + hour, 3, 0, kValueTypeAvg, 1);
        bySignal.signalId = 11;
        bySignal.sigType = kSigTypeAnalog;
    }
    signal(&doc, 1, 4, kLinkSecond, kValueTypeAvg, 1);
    signal(&doc, 1, 5, kLinkSecond, kValueTypeMax, 1);
    signal(&doc, 1, 6, kLinkMinute, kValueTypeCurvePoint, 0).offsetTime = -24;
    signal(&doc, 1, 7, kLinkEmpty, kValueTypeRealtime, 0);
    signal(&doc, 2, 7, 99, kValueTypeRealtime, 0);
    doc.cellAt(26, 0).text = QStringLiteral("全天");
    signal(&doc, 26, 1, kLinkMinute, kValueTypeMax, 0);
    signal(&doc, 26, 2, kLinkEnergy, kValueTypeSum, 0);
    signal(&doc, 26, 3, kLinkMinute, kValueTypeAvg, 2);
    signal(&doc, 26, 4, kLinkMinute, kValueTypeMin, 0);
    signal(&doc, 26, 5, kLinkMinute, kValueTypeSum, 0);
    Cell &total = doc.cellAt(26, 6);
    total.cellType = kCellTypeFormula;
    total.formula = QStringLiteral("=SUM(C2:C25)");
    total.decimalPlaces = 0;
    Cell &broken = doc.cellAt(26, 7);
    broken.cellType = kCellTypeFormula;
    broken.formula = QStringLiteral("=B7+1");
    return doc;
}

void checkDaily(arp::db::Database *db)
{
    Document doc = dailyDocument();
    RunEngine engine(&doc, db);
    engine.setNow(msAt(13, 0));
    QString error;
    expect(engine.run(QDate(2026, 1, 11), &error), QStringLiteral("日报运行：") + error);
    expectShown(doc, 1, 0, QStringLiteral("00:00"), QStringLiteral("时间单元格"));
    expectShown(doc, 25, 0, QStringLiteral("24:00"), QStringLiteral("24 时的时间单元格"));
    bool allHours = true;
    for (int hour = 0; hour < 24; ++hour) {
        if (hour == 5) {
            continue;
        }
        allHours = allHours && shown(doc, 1 + hour, 1) == QString::number(analogValue(11, hour))
                   && shown(doc, 1 + hour, 2) == QStringLiteral("10")
                   && shown(doc, 1 + hour, 3) == QString::number(analogValue(11, hour), 'f', 1);
    }
    expect(allHours, QStringLiteral("每小时的时刻值、电量 10、按 SIGID 找到的小时平均"));
    expectShown(doc, 6, 1, QStringLiteral("*"), QStringLiteral("5 时品质无效为缺数"));
    expectShown(doc, 6, 3, QStringLiteral("*"), QStringLiteral("5 时整小时无效，平均为缺数"));
    expect(doc.cellAt(6, 1).runMessage.contains(QStringLiteral("没有可用数据")),
           QStringLiteral("缺数写明原因"));
    expectShown(doc, 25, 1, QStringLiteral("1200"), QStringLiteral("24 时是次日 0 时的值"));
    expectShown(doc, 25, 2, QStringLiteral("10"), QStringLiteral("24 时段的电量取次日数据"));
    expectShown(doc, 1, 4, QStringLiteral("2.0"), QStringLiteral("秒级 0 时段的时间加权平均"));
    expectShown(doc, 1, 5, QStringLiteral("3.0"), QStringLiteral("秒级 0 时段的最大"));
    expectShown(doc, 1, 6, QStringLiteral("1000"), QStringLiteral("附加偏移 -24 取前一天同一时刻"));
    expectShown(doc, 1, 7, QStringLiteral("*"), QStringLiteral("登记了但没有数据"));
    expectShown(doc, 2, 7, QStringLiteral("*"), QStringLiteral("没有登记"));
    expect(doc.cellAt(2, 7).runMessage.contains(QStringLiteral("没有历史登记")),
           QStringLiteral("没有登记写明原因"));
    expectShown(doc, 26, 1, QStringLiteral("1123"), QStringLiteral("全天最大"));
    expectShown(doc, 26, 2, QStringLiteral("240"), QStringLiteral("全天电量是次日 0 时与当日 0 时表底之差"));
    /* 全天平均只算可用的 23 小时：(1100+…+1123-1105)/23。 */
    const double average = (24.0 * 1100.0 + 276.0 - 1105.0) / 23.0;
    expectShown(doc, 26, 3, QString::number(average, 'f', 2), QStringLiteral("全天时间加权平均"));
    expectShown(doc, 26, 4, QStringLiteral("1100"), QStringLiteral("全天最小"));
    expectShown(doc, 26, 5, QString::number(average * 23.0, 'f', 0), QStringLiteral("遥测累计是时间积分"));
    expectShown(doc, 26, 6, QStringLiteral("240"), QStringLiteral("公式对信号单元格求和"));
    expectShown(doc, 26, 7, QStringLiteral("*"), QStringLiteral("公式引用缺数的信号单元格"));

    /* 「现在」是 11 日 10:30：11 时以后为空，全天平均只算到现在。 */
    Document partial = dailyDocument();
    RunEngine partialEngine(&partial, db);
    partialEngine.setNow(msAt(11, 10, 30));
    expect(partialEngine.run(QDate(2026, 1, 11), &error), QStringLiteral("当天运行：") + error);
    expectShown(partial, 11, 1, QStringLiteral("1110"), QStringLiteral("当前小时有值"));
    expect(shown(partial, 12, 1).isEmpty() && !partial.cellAt(12, 1).missing,
           QStringLiteral("晚于现在的时段为空而不是缺数"));
    const double partialAverage = (1100.0 + 1101.0 + 1102.0 + 1103.0 + 1104.0 + 1106.0 + 1107.0 + 1108.0
                                   + 1109.0 + 0.5 * 1110.0) / 9.5;
    expectShown(partial, 26, 3, arp::report::formatReportNumber(partialAverage, 2),
                QStringLiteral("全天平均只算到现在（NS3000-S 截断显示）"));
}

/* 换表：回零那一小时的电量是 0 并在属性栏标出，全天电量是两只表各自的增量之和，不猜量程。 */
void checkMeterReplacement(arp::db::Database *db)
{
    using namespace arp::report;
    Document doc;
    doc.meta().REPORTNAME = QStringLiteral("换表日报");
    doc.meta().REPORTTYPE = kReportTypeDaily;
    doc.setTimeAxisOrientation(kTimeAxisVertical);
    doc.resize(27, 2);
    for (int hour = 0; hour <= 24; ++hour) {
        Cell &time = doc.cellAt(1 + hour, 0);
        time.cellType = kCellTypeTimeLabel;
        time.offsetTime = hour;
        signal(&doc, 1 + hour, 1, kLinkReplaced, kValueTypeSum, 0);
    }
    signal(&doc, 26, 1, kLinkReplaced, kValueTypeSum, 0);
    RunEngine engine(&doc, db);
    engine.setNow(msAt(13, 0));
    QString error;
    expect(engine.run(QDate(2026, 1, 11), &error), QStringLiteral("换表日报运行：") + error);
    expectShown(doc, 11, 1, QStringLiteral("10"), QStringLiteral("换表前一小时的电量"));
    expectShown(doc, 12, 1, QStringLiteral("0"), QStringLiteral("换表那一小时不计入"));
    expect(doc.cellAt(12, 1).runMessage.contains(QStringLiteral("回零"))
               && doc.cellAt(12, 1).runMessage.contains(QStringLiteral("7110")),
           QStringLiteral("换表那一小时在属性栏标出：") + doc.cellAt(12, 1).runMessage);
    expectShown(doc, 13, 1, QStringLiteral("10"), QStringLiteral("换表后一小时的电量"));
    expect(doc.cellAt(13, 1).runMessage.isEmpty(), QStringLiteral("没有回零的时段不标"));
    expectShown(doc, 26, 1, QStringLiteral("230"), QStringLiteral("全天电量是换表前后两段之和（110 + 120）"));
    expect(doc.cellAt(26, 1).runMessage.contains(QStringLiteral("1 次")),
           QStringLiteral("全天电量标出回零 1 次：") + doc.cellAt(26, 1).runMessage);
}

void checkMonthlyAndYearly(arp::db::Database *db)
{
    using namespace arp::report;
    Document month;
    month.meta().REPORTNAME = QStringLiteral("运行月报");
    month.meta().REPORTTYPE = kReportTypeMonthly;
    month.setTimeAxisOrientation(kTimeAxisVertical);
    month.resize(32, 2);
    for (int day = 0; day < 31; ++day) {
        Cell &time = month.cellAt(1 + day, 0);
        time.cellType = kCellTypeTimeLabel;
        time.offsetTime = day;
        signal(&month, 1 + day, 1, kLinkMinute, kValueTypeMax, 0);
    }
    RunEngine engine(&month, db);
    engine.setNow(QDateTime(QDate(2026, 3, 1), QTime(0, 0)).toMSecsSinceEpoch());
    QString error;
    expect(engine.run(QDate(2026, 1, 20), &error), QStringLiteral("一月月报：") + error);
    expectShown(month, 10, 0, QStringLiteral("10日"), QStringLiteral("月报的时间单元格"));
    expectShown(month, 10, 1, QStringLiteral("1023"), QStringLiteral("10 日最大"));
    expectShown(month, 11, 1, QStringLiteral("1123"), QStringLiteral("11 日最大"));
    expectShown(month, 12, 1, QStringLiteral("1223"), QStringLiteral("12 日最大"));
    expectShown(month, 1, 1, QStringLiteral("*"), QStringLiteral("1 日没有数据"));
    expectShown(month, 31, 0, QStringLiteral("31日"), QStringLiteral("一月有 31 日"));
    expect(engine.run(QDate(2026, 2, 1), &error), QStringLiteral("二月月报：") + error);
    expect(shown(month, 29, 0).isEmpty() && shown(month, 31, 1).isEmpty() && !month.cellAt(31, 1).missing,
           QStringLiteral("二月没有 29～31 日，时间和数据都为空"));
    expectShown(month, 28, 0, QStringLiteral("28日"), QStringLiteral("二月 28 日"));

    Document year;
    year.meta().REPORTNAME = QStringLiteral("运行年报");
    year.meta().REPORTTYPE = kReportTypeYearly;
    year.setTimeAxisOrientation(kTimeAxisHorizontal);
    year.resize(2, 13);
    for (int m = 0; m < 12; ++m) {
        Cell &time = year.cellAt(0, 1 + m);
        time.cellType = kCellTypeTimeLabel;
        time.offsetTime = m;
        signal(&year, 1, 1 + m, kLinkMinute, kValueTypeMax, 0);
    }
    RunEngine yearEngine(&year, db);
    yearEngine.setNow(QDateTime(QDate(2026, 3, 15), QTime(0, 0)).toMSecsSinceEpoch());
    expect(yearEngine.run(QDate(2026, 6, 1), &error), QStringLiteral("年报：") + error);
    expectShown(year, 0, 1, QStringLiteral("1月"), QStringLiteral("年报的时间单元格"));
    expectShown(year, 1, 1, QStringLiteral("1223"), QStringLiteral("一月最大（横向时间轴）"));
    expectShown(year, 1, 2, QStringLiteral("*"), QStringLiteral("二月没有数据"));
    expect(shown(year, 1, 4).isEmpty(), QStringLiteral("四月晚于现在，为空"));
}

/* 性能用的登记：count 个遥测分钟级（101 起编号），从 first 起 days 天，每分钟一个点。 */
bool writeBenchHistory(arp::db::Database *db, int count, const QDate &first, int days,
                       QString *error)
{
    for (int i = 0; i < count; ++i) {
        if (!db->exec(
                QStringLiteral("INSERT INTO HTDAYSTORE (ID, SIGTYPE, SIGID, SIGNAME, STOREMODE, "
                               "STOREPERIOD, SITENAME, BAYNAME, EQUIPNAME) VALUES "
                               "(%1, 1, %1, '性能遥测%2', 1, 60, '测试站', '性能间隔', '测试设备')")
                    .arg(101 + i)
                    .arg(i + 1),
                error)) {
            return false;
        }
    }
    arp::hisstore::RelationalBackend backend(db);
    QList<Segment> batch;
    for (int d = 0; d < days; ++d) {
        for (int i = 0; i < count; ++i) {
            Segment segment;
            segment.linkId = 101 + i;
            segment.storeMode = arp::hisstore::kStoreMinute;
            segment.startMs = QDateTime(first.addDays(d), QTime(0, 0)).toMSecsSinceEpoch();
            segment.periodMs = 60000;
            for (int m = 0; m < 1440; ++m) {
                segment.points.append(
                    HistoryPoint(segment.startMs + m * 60000LL,
                                 100.0 * (i + 1) + std::sin((d * 1440 + m) / 300.0) * 20.0, 0));
            }
            batch << segment;
        }
        if (!backend.writeSegments(batch, error)) {
            return false;
        }
        batch.clear();
    }
    return true;
}

/* 性能用的报表：rows×count 个信号格，第一列是时间单元格，每格取 valueType。 */
Document benchReport(int reportType, int rows, int count, int valueType)
{
    using namespace arp::report;
    Document doc;
    doc.meta().REPORTNAME = QStringLiteral("性能报表");
    doc.meta().REPORTTYPE = reportType;
    doc.setTimeAxisOrientation(kTimeAxisVertical);
    doc.resize(rows + 1, count + 1);
    for (int r = 0; r < rows; ++r) {
        Cell &time = doc.cellAt(1 + r, 0);
        time.cellType = kCellTypeTimeLabel;
        time.offsetTime = r;
        for (int i = 0; i < count; ++i) {
            signal(&doc, 1 + r, 1 + i, 101 + i, valueType, 2);
        }
    }
    return doc;
}

/* --bench：20 个遥测分钟级一年，运行日报、月报、年报，打印耗时（不判对错）。 */
int runBench(const QString &driver, const QString &schema)
{
    using namespace arp::report;
    QTemporaryDir dir;
    arp::db::Database db;
    QString error;
    const QDate first(2025, 1, 1);
    QElapsedTimer timer;
    timer.start();
    if (!dir.isValid() || !buildDatabase(driver, schema, dir.path(), &db, &error)
        || !writeBenchHistory(&db, 20, first, 365, &error)) {
        errorStream() << kProgram << QStringLiteral(": 建性能库失败：") << error << "\n";
        return 1;
    }
    std::printf("写入 20 个信号一年的分钟数据：%.0f ms\n", timer.nsecsElapsed() / 1e6);
    struct Case {
        const char *name;
        int type;
        int rows;
        int valueType;
    };
    const Case cases[] = {{"日报 24 行 时刻值", kReportTypeDaily, 24, kValueTypeRealtime},
                          {"日报 24 行 平均", kReportTypeDaily, 24, kValueTypeAvg},
                          {"月报 31 行 最大", kReportTypeMonthly, 31, kValueTypeMax},
                          {"月报 31 行 平均", kReportTypeMonthly, 31, kValueTypeAvg},
                          {"年报 12 行 最大", kReportTypeYearly, 12, kValueTypeMax},
                          {"年报 12 行 平均", kReportTypeYearly, 12, kValueTypeAvg}};
    std::printf("情形\t信号格\t运行 ms\n");
    for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); ++k) {
        Document doc = benchReport(cases[k].type, cases[k].rows, 20, cases[k].valueType);
        RunEngine engine(&doc, &db);
        engine.setNow(QDateTime(QDate(2026, 6, 1), QTime(0, 0)).toMSecsSinceEpoch());
        timer.restart();
        const bool ok = engine.run(QDate(2025, 6, 15), &error);
        std::printf("%s\t%d\t%.1f%s\n", cases[k].name, cases[k].rows * 20,
                    timer.nsecsElapsed() / 1e6, ok ? "" : " 出错");
    }
    db.close();
    return 0;
}

void checkWithoutDatabase()
{
    Document doc = dailyDocument();
    RunEngine engine(&doc, nullptr);
    engine.setNow(msAt(13, 0));
    QString error;
    expect(!engine.run(QDate(2026, 1, 11), &error) && error.contains(QStringLiteral("配置库")),
           QStringLiteral("没有数据库时运行报错：") + error);
    expectShown(doc, 2, 1, QStringLiteral("*"), QStringLiteral("没有数据库时信号单元格为缺数"));
    expectShown(doc, 2, 0, QStringLiteral("01:00"), QStringLiteral("没有数据库时时间单元格照常显示"));
}

/* 核对 NS3000-S 47 种统计码、Mode 0 vs Mode 1、合格率、自定义跨度、15 分钟格与空数据诊断。 */
void checkStatCodes(arp::db::Database *db)
{
    using namespace arp::report;
    auto setStat = [](Document *doc, int r, int c, qint64 linkId, int statCode, qint64 offset,
                      int decimals) -> Cell & {
        Cell &cell = doc->cellAt(r, c);
        cell.cellType = kCellTypeSignal;
        cell.linkId = linkId;
        cell.statType = statCode;
        cell.offsetTime = offset;
        cell.decimalPlaces = decimals;
        return cell;
    };

    /* 1) 日报遥测与电度统计码（Mode 0 全采样 vs Mode 1 24 整点） */
    Document day;
    day.meta().REPORTTYPE = kReportTypeDaily;
    day.resize(14, 4);
    day.setShowQueryRange(true);
    day.setQueryRangeCell(0, 0);
    setStat(&day, 1, 0, kLinkMinute, kStatDayAnalogHour, 8, 0);        // 08:00 -> 1108
    setStat(&day, 2, 0, kLinkSecond, kStatDayAnalog15Min, 30, 1);      // 00:30 -> 3.0
    setStat(&day, 3, 0, kLinkSecond, kStatDayAnalogMax, 0, 1);         // Mode0: 3.0 (00:30:00)
    setStat(&day, 4, 0, kLinkSecond, kStatDayAnalogMaxTime, 0, 0);     // Mode0: 00:30:00
    setStat(&day, 5, 0, kLinkMinute, kStatDayAnalogMin, 0, 0);         // 1100
    setStat(&day, 6, 0, kLinkMinute, kStatDayAnalogMinTime, 0, 0);     // 00:00:00
    Cell &okRatio = setStat(&day, 7, 0, kLinkMinute, kStatDayAnalogOkRatio, 0, 2);
    okRatio.hasLowLimit = true; okRatio.lowLimit = 1105.0;
    okRatio.hasUpLimit = true; okRatio.upLimit = 1115.0;
    Cell &upRatio = setStat(&day, 8, 0, kLinkMinute, kStatDayAnalogUpRatio, 0, 2);
    upRatio.hasLowLimit = true; upRatio.lowLimit = 1105.0;
    upRatio.hasUpLimit = true; upRatio.upLimit = 1115.0;
    Cell &lowRatio = setStat(&day, 9, 0, kLinkMinute, kStatDayAnalogLowRatio, 0, 2);
    lowRatio.hasLowLimit = true; lowRatio.lowLimit = 1105.0;
    lowRatio.hasUpLimit = true; lowRatio.upLimit = 1115.0;
    setStat(&day, 1, 1, kLinkEnergy, kStatDayPowerHourMeter, 0, 0);     // 11日00:00表底 = 5240
    setStat(&day, 2, 1, kLinkEnergy, kStatDayPowerHourEnergy, 2, 0);    // 02:00~03:00 = 10
    setStat(&day, 3, 1, kLinkEnergy, kStatDayPowerMaxHourEnergy, 0, 0); // 10
    setStat(&day, 4, 1, kLinkEnergy, kStatDayPowerMaxHourTime, 0, 0);   // 00:00:00
    setStat(&day, 5, 1, kLinkEnergy, kStatDayPowerAvgHourEnergy, 0, 0); // 10
    setStat(&day, 6, 1, kLinkEnergy, kStatDayPowerSum, 0, 0);           // 240
    setStat(&day, 7, 1, kLinkEnergy, kStatDayPowerValley, 0, 0);        // 8457 谷时段 8h * 10 = 80
    setStat(&day, 8, 1, kLinkEnergy, kStatDayPowerFlat, 0, 0);          // 8458 平时段 10h * 10 = 100
    setStat(&day, 9, 1, kLinkMinute, kStatDayAnalogOkRatio, 0, 2);      // 未设 UP/LOW 上下限 -> 缺数 *
    setStat(&day, 10, 1, kLinkMinute, 0x1400, 0, 0);                    // 非法周期位 -> 缺数 *
    /* 15 分钟时间单元格（OFFSETTIME = 102 => +30 min = 00:30） */
    day.cellAt(10, 0).cellType = kCellTypeTimeLabel;
    day.cellAt(10, 0).offsetTime = kTimeOffset15MinBase + 2;

    RunEngine dayEngine(&day, db);
    dayEngine.setNow(msAt(13, 0));
    QString error;
    expect(dayEngine.run(QDate(2026, 1, 11), &error), QStringLiteral("NS3000-S 日报统计运行：") + error);
    expect(day.cellAt(0, 0).runDisplay().contains(QStringLiteral("2026-01-11 00:00")),
           QStringLiteral("ISQUERYSHOW=1 写入查询时间范围"));
    expectShown(day, 1, 0, QStringLiteral("1108"), QStringLiteral("4352 整点值"));
    expectShown(day, 2, 0, QStringLiteral("3.0"), QStringLiteral("4361 15分钟值"));
    expectShown(day, 3, 0, QStringLiteral("3.0"), QStringLiteral("4353 Mode0 最大值"));
    expectShown(day, 4, 0, QStringLiteral("00:30:00"), QStringLiteral("4355 Mode0 最大值发生时刻"));
    expectShown(day, 5, 0, QStringLiteral("1100"), QStringLiteral("4354 最小值"));
    expectShown(day, 6, 0, QStringLiteral("00:00:00"), QStringLiteral("4356 最小值发生时刻"));
    /* 11日 00:00..24:00 共 25 个整点，5时无效剩 24 个有效点：1100..1104(5个<1105), 1106..1115(10个合格), 1116..1123+1200(9个>1115) */
    expectShown(day, 7, 0, formatReportNumber(10.0 / 24.0, 2), QStringLiteral("4358 合格率"));
    expectShown(day, 8, 0, formatReportNumber(9.0 / 24.0, 2), QStringLiteral("4359 越上限率"));
    expectShown(day, 9, 0, formatReportNumber(5.0 / 24.0, 2), QStringLiteral("4360 越下限率"));
    expectShown(day, 10, 0, QStringLiteral("00:30"), QStringLiteral("15 分钟时间单元格 (offset=102)"));
    expectShown(day, 1, 1, QStringLiteral("5240"), QStringLiteral("8448 电度整点表计数"));
    expectShown(day, 2, 1, QStringLiteral("10"), QStringLiteral("8449 整点时段电度量"));
    expectShown(day, 3, 1, QStringLiteral("10"), QStringLiteral("8450 最大整点时段电度量"));
    expectShown(day, 4, 1, QStringLiteral("00:00:00"), QStringLiteral("8452 最大整点时段"));
    expectShown(day, 5, 1, QStringLiteral("10"), QStringLiteral("8454 平均整点时段电度量"));
    expectShown(day, 6, 1, QStringLiteral("240"), QStringLiteral("8455 日累计电度量"));
    expectShown(day, 7, 1, QStringLiteral("80"), QStringLiteral("RPT-03：8457 谷时段电度量"));
    expectShown(day, 8, 1, QStringLiteral("100"), QStringLiteral("RPT-03：8458 平时段电度量"));
    expectShown(day, 9, 1, QStringLiteral("*"), QStringLiteral("RPT-03：未配置 UP/LOW 的合格率标记缺数 *"));
    expectShown(day, 10, 1, QStringLiteral("*"), QStringLiteral("RPT-03：非法周期码 0x1400 标记缺数 *"));

    /* Mode 1（仅按 24 整点）：秒级点 00:00 为 1、00:30 为 3、01:00 为 3，Mode 1 下最大发生在整点 01:00:00 */
    day.setMaxMinMode(kStatModeHourlyClock);
    expect(dayEngine.run(QDate(2026, 1, 11), &error), QStringLiteral("Mode 1 运行：") + error);
    expectShown(day, 4, 0, QStringLiteral("01:00:00"), QStringLiteral("Mode 1 最大值时刻落在整点 01:00:00"));

    /* 2) 月报与年报统计码（含最大/最小日期与 4870/4871 顺序核对） */
    Document month;
    month.meta().REPORTTYPE = kReportTypeMonthly;
    month.resize(6, 2);
    setStat(&month, 0, 0, kLinkMinute, kStatMonthAnalogDayMax, 10, 0);     // 11日最大 1123
    setStat(&month, 1, 0, kLinkMinute, kStatMonthAnalogMax, 0, 0);         // 月最大 1223
    setStat(&month, 2, 0, kLinkMinute, kStatMonthAnalogMaxTime, 0, 0);     // 2026-01-12 23:00:00
    setStat(&month, 0, 1, kLinkEnergy, kStatMonthPowerDaySum, 10, 0);      // 11日累计 240
    setStat(&month, 1, 1, kLinkEnergy, kStatMonthPowerMaxDayDate, 0, 0);   // 2026-01-10
    setStat(&month, 2, 1, kLinkEnergy, kStatMonthPowerSum, 0, 0);          // 10+11日有完整起止表底=480
    RunEngine monthEngine(&month, db);
    monthEngine.setNow(QDateTime(QDate(2026, 2, 1), QTime(0, 0)).toMSecsSinceEpoch());
    expect(monthEngine.run(QDate(2026, 1, 1), &error), QStringLiteral("月报统计运行：") + error);
    expectShown(month, 0, 0, QStringLiteral("1123"), QStringLiteral("4608 月报日最大值"));
    expectShown(month, 1, 0, QStringLiteral("1223"), QStringLiteral("4613 月最大值"));
    expectShown(month, 2, 0, QStringLiteral("2026-01-12 23:00:00"), QStringLiteral("4615 月最大值时刻"));
    expectShown(month, 0, 1, QStringLiteral("240"), QStringLiteral("8709 月报日累计电度量"));
    expectShown(month, 1, 1, QStringLiteral("2026-01-10"), QStringLiteral("8712 最大日电度日期"));

    Document year;
    year.meta().REPORTTYPE = kReportTypeYearly;
    year.resize(5, 2);
    setStat(&year, 0, 0, kLinkMinute, kStatYearAnalogMax, 0, 0);           // 4869: 1223
    setStat(&year, 1, 0, kLinkMinute, kStatYearAnalogMaxTime, 0, 0);       // 4870: 2026-01-12 23:00:00
    setStat(&year, 2, 0, kLinkMinute, kStatYearAnalogMin, 0, 0);           // 4871: 1000
    setStat(&year, 0, 1, kLinkEnergy, kStatYearPowerMaxMonthDate, 0, 0);   // 8963: 2026-01
    RunEngine yearEngine(&year, db);
    yearEngine.setNow(QDateTime(QDate(2026, 3, 1), QTime(0, 0)).toMSecsSinceEpoch());
    expect(yearEngine.run(QDate(2026, 1, 1), &error), QStringLiteral("年报统计运行：") + error);
    expectShown(year, 0, 0, QStringLiteral("1223"), QStringLiteral("4869 年最大值"));
    expectShown(year, 1, 0, QStringLiteral("2026-01-12 23:00:00"), QStringLiteral("4870 年最大值时刻"));
    expectShown(year, 2, 0, QStringLiteral("1000"), QStringLiteral("4871 年最小值"));
    expectShown(year, 0, 1, QStringLiteral("2026-01"), QStringLiteral("8963 最大月电度月"));

    /* 3) 自定义查询跨度（11日 08:00 起 6 小时）与空数据诊断 */
    Document custom;
    custom.meta().REPORTTYPE = kReportTypeDaily;
    custom.resize(2, 1);
    setStat(&custom, 0, 0, kLinkMinute, kStatDayAnalogHour, 0, 0);  // 08:00 -> 1108
    setStat(&custom, 1, 0, kLinkMinute, kStatDayAnalogHour, 5, 0);  // 13:00 -> 1113
    RunEngine customEngine(&custom, db);
    customEngine.setNow(msAt(13, 0));
    const Period subDay(kReportTypeDaily, QDateTime(QDate(2026, 1, 11), QTime(8, 0)), 6);
    expect(customEngine.run(subDay, &error), QStringLiteral("自定义跨度运行：") + error);
    expectShown(custom, 0, 0, QStringLiteral("1108"), QStringLiteral("08:00 起点偏移 0"));
    expectShown(custom, 1, 0, QStringLiteral("1113"), QStringLiteral("08:00 起点偏移 5"));

    expect(customEngine.run(QDate(2025, 1, 1), &error) && customEngine.diagnostics().hasEmptyDataWarning()
               && customEngine.diagnostics().emptyDataMessage().contains(QStringLiteral("未查到可用历史数据")),
           QStringLiteral("无历史数据时给出明确诊断提示"));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    arp::core::Cli cli(kProgram,
                       "用法：arp_report_run_check [--bench] <arp_db_sqlite 驱动> <01_schema.sql>\n"
                       "在临时 SQLite 库里写入已知历史，核对报表运行的取数。");
    cli.addOption("bench", false,
                  "20 个遥测分钟级一年，打印日报、月报、年报的运行耗时（不判对错）");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() != 2) {
        std::fprintf(stderr, "%s: 需要两个参数：驱动路径和建库脚本，用 --help 查看用法\n", kProgram);
        return arp::core::kExitUsage;
    }
    const QStringList args = QCoreApplication::arguments();
    if (cli.has("bench")) {
        return runBench(args.at(args.size() - 2), args.at(args.size() - 1));
    }
    QTemporaryDir dir;
    arp::db::Database db;
    QString error;
    if (!dir.isValid() || !buildDatabase(args.at(args.size() - 2), args.at(args.size() - 1), dir.path(), &db,
                                         &error)) {
        errorStream() << kProgram << QStringLiteral(": 建临时库失败：") << error << "\n";
        return 1;
    }
    arp::hisstore::RelationalBackend backend(&db);
    if (!writeHistory(&backend, &error)) {
        errorStream() << kProgram << QStringLiteral(": 写历史失败：") << error << "\n";
        return 1;
    }
    checkDaily(&db);
    checkMeterReplacement(&db);
    checkMonthlyAndYearly(&db);
    checkStatCodes(&db);
    checkWithoutDatabase();
    db.close();
    if (g_failures > 0) {
        errorStream() << kProgram << ": " << g_failures << QStringLiteral(" 项失败，共 ") << g_checks << QStringLiteral(" 项\n");
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
