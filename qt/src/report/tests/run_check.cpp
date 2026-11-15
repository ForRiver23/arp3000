/*
 * arp_report_run_check：报表运行读真历史的自检。
 * 在临时 SQLite 库里登记 HTDAYSTORE，用 hisstore 的 RelationalBackend 写入已知曲线
 * （与 arp_hisstore 写库同一条路径，CURVEVALUE 是 CurveCodec 编码），再运行日报、月报、年报，
 * 逐格核对：时刻值、最大、最小、时间加权平均、遥脉电量、遥测积分、附加偏移、秒级登记、
 * 按 SIGID 找登记、缺数与无效品质、没有登记、晚于「现在」的时段为空、月报超出本月的日子为空、
 * 公式引用信号单元格、没有数据库时的提示。合成数据，日期取 2026 年 1 月（不跨夏令时）。
 */

#include "arp/core/cli.h"
#include "arp/db/database.h"
#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/hisstore/store_units.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"
#include "arp/report/report_run_engine.h"
#include "arp/scada/quality.h"

#include <QCoreApplication>
#include <QDateTime>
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
using arp::report::ReportCell;
using arp::report::ReportDocument;
using arp::report::ReportRunEngine;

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

ReportCell &signal(ReportDocument *doc, int row, int col, qint64 linkId, int valueType, int decimals)
{
    ReportCell &cell = doc->cellAt(row, col);
    cell.cellType = arp::report::kCellTypeSignal;
    cell.linkId = linkId;
    cell.valueType = valueType;
    cell.decimalPlaces = decimals;
    return cell;
}

QString shown(const ReportDocument &doc, int row, int col)
{
    return doc.cellAt(row, col).runDisplay();
}

void expectShown(const ReportDocument &doc, int row, int col, const QString &expected, const QString &what)
{
    const QString actual = shown(doc, row, col);
    expect(actual == expected, QStringLiteral("%1：%2 应为 %3，实际 %4 %5")
                                   .arg(what, doc.cellAt(row, col).cellKey(), expected, actual,
                                        doc.cellAt(row, col).runMessage));
}

/* 日报，时间轴纵向：A2..A26 是 0～24 时，第 27 行是整天的汇总。 */
ReportDocument dailyDocument()
{
    using namespace arp::report;
    ReportDocument doc;
    doc.meta().REPORTNAME = QStringLiteral("运行日报");
    doc.meta().REPORTTYPE = kReportTypeDaily;
    doc.setTimeAxisOrientation(kTimeAxisVertical);
    doc.resize(28, 8);
    doc.cellAt(0, 0).text = QStringLiteral("时间");
    for (int hour = 0; hour <= 24; ++hour) {
        ReportCell &time = doc.cellAt(1 + hour, 0);
        time.cellType = kCellTypeTimeLabel;
        time.offsetTime = hour;
        signal(&doc, 1 + hour, 1, kLinkMinute, kValueTypeRealtime, 0);
        signal(&doc, 1 + hour, 2, kLinkEnergy, kValueTypeSum, 0);
        ReportCell &bySignal = signal(&doc, 1 + hour, 3, 0, kValueTypeAvg, 1);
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
    ReportCell &total = doc.cellAt(26, 6);
    total.cellType = kCellTypeFormula;
    total.formula = QStringLiteral("=SUM(C2:C25)");
    total.decimalPlaces = 0;
    ReportCell &broken = doc.cellAt(26, 7);
    broken.cellType = kCellTypeFormula;
    broken.formula = QStringLiteral("=B7+1");
    return doc;
}

void checkDaily(arp::db::Database *db)
{
    ReportDocument doc = dailyDocument();
    ReportRunEngine engine(&doc, db);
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
    ReportDocument partial = dailyDocument();
    ReportRunEngine partialEngine(&partial, db);
    partialEngine.setNow(msAt(11, 10, 30));
    expect(partialEngine.run(QDate(2026, 1, 11), &error), QStringLiteral("当天运行：") + error);
    expectShown(partial, 11, 1, QStringLiteral("1110"), QStringLiteral("当前小时有值"));
    expect(shown(partial, 12, 1).isEmpty() && !partial.cellAt(12, 1).missing,
           QStringLiteral("晚于现在的时段为空而不是缺数"));
    const double partialAverage = (1100.0 + 1101.0 + 1102.0 + 1103.0 + 1104.0 + 1106.0 + 1107.0 + 1108.0
                                   + 1109.0 + 0.5 * 1110.0) / 9.5;
    expectShown(partial, 26, 3, QString::number(partialAverage, 'f', 2), QStringLiteral("全天平均只算到现在"));
}

/* 换表：回零那一小时的电量是 0 并在属性栏标出，全天电量是两只表各自的增量之和，不猜量程。 */
void checkMeterReplacement(arp::db::Database *db)
{
    using namespace arp::report;
    ReportDocument doc;
    doc.meta().REPORTNAME = QStringLiteral("换表日报");
    doc.meta().REPORTTYPE = kReportTypeDaily;
    doc.setTimeAxisOrientation(kTimeAxisVertical);
    doc.resize(27, 2);
    for (int hour = 0; hour <= 24; ++hour) {
        ReportCell &time = doc.cellAt(1 + hour, 0);
        time.cellType = kCellTypeTimeLabel;
        time.offsetTime = hour;
        signal(&doc, 1 + hour, 1, kLinkReplaced, kValueTypeSum, 0);
    }
    signal(&doc, 26, 1, kLinkReplaced, kValueTypeSum, 0);
    ReportRunEngine engine(&doc, db);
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
    ReportDocument month;
    month.meta().REPORTNAME = QStringLiteral("运行月报");
    month.meta().REPORTTYPE = kReportTypeMonthly;
    month.setTimeAxisOrientation(kTimeAxisVertical);
    month.resize(32, 2);
    for (int day = 0; day < 31; ++day) {
        ReportCell &time = month.cellAt(1 + day, 0);
        time.cellType = kCellTypeTimeLabel;
        time.offsetTime = day;
        signal(&month, 1 + day, 1, kLinkMinute, kValueTypeMax, 0);
    }
    ReportRunEngine engine(&month, db);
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

    ReportDocument year;
    year.meta().REPORTNAME = QStringLiteral("运行年报");
    year.meta().REPORTTYPE = kReportTypeYearly;
    year.setTimeAxisOrientation(kTimeAxisHorizontal);
    year.resize(2, 13);
    for (int m = 0; m < 12; ++m) {
        ReportCell &time = year.cellAt(0, 1 + m);
        time.cellType = kCellTypeTimeLabel;
        time.offsetTime = m;
        signal(&year, 1, 1 + m, kLinkMinute, kValueTypeMax, 0);
    }
    ReportRunEngine yearEngine(&year, db);
    yearEngine.setNow(QDateTime(QDate(2026, 3, 15), QTime(0, 0)).toMSecsSinceEpoch());
    expect(yearEngine.run(QDate(2026, 6, 1), &error), QStringLiteral("年报：") + error);
    expectShown(year, 0, 1, QStringLiteral("1月"), QStringLiteral("年报的时间单元格"));
    expectShown(year, 1, 1, QStringLiteral("1223"), QStringLiteral("一月最大（横向时间轴）"));
    expectShown(year, 1, 2, QStringLiteral("*"), QStringLiteral("二月没有数据"));
    expect(shown(year, 1, 4).isEmpty(), QStringLiteral("四月晚于现在，为空"));
}

void checkWithoutDatabase()
{
    ReportDocument doc = dailyDocument();
    ReportRunEngine engine(&doc, nullptr);
    engine.setNow(msAt(13, 0));
    QString error;
    expect(!engine.run(QDate(2026, 1, 11), &error) && error.contains(QStringLiteral("配置库")),
           QStringLiteral("没有数据库时运行报错：") + error);
    expectShown(doc, 2, 1, QStringLiteral("*"), QStringLiteral("没有数据库时信号单元格为缺数"));
    expectShown(doc, 2, 0, QStringLiteral("01:00"), QStringLiteral("没有数据库时时间单元格照常显示"));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    arp::core::Cli cli(kProgram, "用法：arp_report_run_check <arp_db_sqlite 驱动> <01_schema.sql>\n"
                                 "在临时 SQLite 库里写入已知历史，核对报表运行的取数。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() != 2) {
        std::fprintf(stderr, "%s: 需要两个参数：驱动路径和建库脚本，用 --help 查看用法\n", kProgram);
        return arp::core::kExitUsage;
    }
    const QStringList args = QCoreApplication::arguments();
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
    checkWithoutDatabase();
    db.close();
    if (g_failures > 0) {
        errorStream() << kProgram << ": " << g_failures << QStringLiteral(" 项失败，共 ") << g_checks << QStringLiteral(" 项\n");
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
