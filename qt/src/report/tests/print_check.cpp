/*
 * arp_report_print_check：报表打印与定时自动打印的自检。不用真实打印机，打印都输出到 PDF。
 * 核对：打印设置（份数、自动打印、打印时间）的存取与 OLE 日期换算、本机页面设置的存取、
 * 打印份数（两份的 PDF 页数是一份的两倍）、报表页的打印接口，以及定时自动打印：
 * 不到时间不打、到时间打上一期（日报前一天、月报上个月）、同一进程不重打、
 * 重启后看报表存档不重打、第二天再打、没打开自动打印的报表不打、本机开关；
 * 运行出错的报表不打不存档，报表清单读不出来时界面只提示一次。
 * 临时 SQLite 库与合成历史；本机设置写进临时目录里的 ini，不碰用户的设置。
 */

#include "arp/core/cli.h"
#include "arp/db/database.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/hisstore/store_units.h"
#include "arp/report/report_archive.h"
#include "arp/report/report_auto_printer.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"
#include "arp/report/report_page.h"
#include "arp/report/report_printer.h"
#include "arp/report/report_repository.h"
#include "arp/report/report_signal_mapper.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QPrinter>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTime>
#include <QtDebug>

#include <cmath>
#include <cstdio>

namespace {

using arp::report::ReportAutoPrinter;
using arp::report::ReportDocument;
using arp::report::ReportPrinter;
using arp::report::ReportRepository;

const char kProgram[] = "arp_report_print_check";

int g_failures = 0;
int g_checks = 0;

/* 自动打印的底层原文只写 qWarning，这里把警告文字收下来，核对原文没有进界面。 */
QStringList g_warnings;

void captureWarning(QtMsgType type, const QMessageLogContext &, const QString &text)
{
    if (type == QtWarningMsg) {
        g_warnings.append(text);
    }
}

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

QDateTime at(int year, int month, int day, int hour, int minute = 0)
{
    return QDateTime(QDate(year, month, day), QTime(hour, minute));
}

bool buildDatabase(const QString &driver, const QString &schema, const QString &dir, arp::db::Database *db,
                   QString *error)
{
    const QString ini = dir + QStringLiteral("/print.ini");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, dir + QStringLiteral("/print.sqlite"))
                   .toUtf8());
    file.close();
    int statements = 0;
    if (!db->loadFromIni(ini, error) || !db->open(error) || !db->execScript(schema, &statements, error)
        || !db->exec(QStringLiteral("INSERT INTO HTDAYSTORE (ID, SIGTYPE, SIGID, SIGNAME, STOREMODE, STOREPERIOD, "
                                    "SITENAME, BAYNAME, EQUIPNAME) VALUES (1, 1, 11, '测试遥测', 1, 60, "
                                    "'测试站', '测试间隔', '测试设备')"),
                     error)) {
        return false;
    }
    arp::hisstore::RelationalBackend backend(db);
    for (int day = 10; day <= 11; ++day) {
        arp::hisstore::Segment segment;
        segment.linkId = 1;
        segment.storeMode = arp::hisstore::kStoreMinute;
        segment.startMs = at(2026, 1, day, 0).toMSecsSinceEpoch();
        segment.periodMs = 3600000;
        for (int hour = 0; hour < 24; ++hour) {
            segment.points.append(arp::hisstore::HistoryPoint(segment.startMs + hour * segment.periodMs,
                                                              day * 100.0 + hour, 0));
        }
        if (!backend.writeSegment(segment, error)) {
            return false;
        }
    }
    return true;
}

/* 一张铺了信号的报表：B 列是测试遥测的小时平均。 */
ReportDocument reportOf(int type, const QString &name, bool automatic, const QTime &time, int copies)
{
    ReportDocument doc = ReportDocument::startingLayout(type, name);
    arp::report::HTDAYSTORE registration;
    registration.ID = 1;
    registration.SIGID = 11;
    registration.SIGTYPE = 1;
    registration.SIGNAME = QStringLiteral("测试遥测");
    arp::report::ReportSignalMapper::applyBindings(&doc, QRect(1, 1, 1, doc.rowCount() - 2),
                                                   QList<arp::report::HTDAYSTORE>() << registration,
                                                   arp::report::kValueTypeAvg);
    doc.setPrintCopies(copies);
    doc.setAutoPrint(automatic);
    doc.setPrintTime(time);
    return doc;
}

/* PDF 的页数：数「/Type /Page」（不含「/Pages」）。 */
int pdfPages(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return -1;
    }
    const QByteArray content = file.readAll();
    const QByteArray marker("/Type /Page");
    int pages = 0;
    for (int at = content.indexOf(marker); at >= 0; at = content.indexOf(marker, at + marker.size())) {
        if (at + marker.size() >= content.size() || content.at(at + marker.size()) != 's') {
            ++pages;
        }
    }
    return pages;
}

int printToPdf(const ReportDocument &doc, const QString &path, QSettings *settings, QString *error)
{
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(path);
    ReportPrinter::prepare(&printer, doc, doc.meta().REPORTNAME, settings);
    if (!ReportPrinter::print(doc, false, doc.meta().REPORTNAME, &printer, error)) {
        return -1;
    }
    return pdfPages(path);
}

void checkSettings(arp::db::Database *db, QSettings *settings, const QString &dir)
{
    ReportRepository repo(db);
    QString error;
    ReportDocument daily = reportOf(arp::report::kReportTypeDaily, QStringLiteral("自动日报"), true, QTime(8, 0), 2);
    ReportDocument plain = reportOf(arp::report::kReportTypeDaily, QStringLiteral("手动日报"), false, QTime(8, 0), 1);
    ReportDocument monthly = reportOf(arp::report::kReportTypeMonthly, QStringLiteral("自动月报"), true,
                                      QTime(8, 30), 1);
    expect(repo.saveReport(&daily, &error) && repo.saveReport(&plain, &error) && repo.saveReport(&monthly, &error),
           QStringLiteral("保存三张报表：") + error);
    ReportDocument loaded;
    expect(repo.loadReport(daily.meta().REPORTID, &loaded, &error) && loaded.printCopies() == 2 && loaded.autoPrint()
               && loaded.printTime() == QTime(8, 0),
           QStringLiteral("份数、自动打印、打印时间存进去再读出来"));
    QList<arp::DbRow> rows;
    expect(db->queryRows(QStringLiteral("SELECT PRINTTIME FROM REPORTINFOU WHERE REPORTID = 1"),
                         QList<arp::DbParam>(), &rows, &error)
               && !rows.isEmpty() && std::fabs(rows.at(0).at(0).text().toDouble() - 8.0 / 24.0) < 1e-9,
           QStringLiteral("打印时间按 OLE 日期的小数部分存（8 点是 1/3 天）"));
    QList<qint64> ids;
    expect(repo.autoPrintReportIds(&ids, &error) && ids == (QList<qint64>() << 1 << 3),
           QStringLiteral("打开自动打印的报表是 1 和 3"));

    ReportDocument olePart;
    olePart.keptMetaColumns().insert(QStringLiteral("PRINTTIME"), QStringLiteral("45000.25"));
    expect(olePart.printTime() == QTime(6, 0), QStringLiteral("45000.25 是 6 点"));
    olePart.setPrintTime(QTime(7, 0));
    expect(std::fabs(olePart.keptMetaColumns().value(QStringLiteral("PRINTTIME")).toString().toDouble()
                     - (45000.0 + 7.0 / 24.0))
               < 1e-9,
           QStringLiteral("改打印时间保留整数部分"));
    expect(ReportDocument().printCopies() == 1 && !ReportDocument().autoPrint(),
           QStringLiteral("没有设置时 1 份、不自动打印"));

    QPageLayout landscape(QPageSize(QPageSize::A3), QPageLayout::Landscape, QMarginsF(10, 12, 10, 12),
                          QPageLayout::Millimeter);
    ReportPrinter::savePageLayout(1, landscape, settings);
    const QPageLayout back = ReportPrinter::loadPageLayout(1, settings);
    expect(back.pageSize().id() == QPageSize::A3 && back.orientation() == QPageLayout::Landscape
               && std::fabs(back.margins(QPageLayout::Millimeter).top() - 12.0) < 0.01,
           QStringLiteral("本机记住的页面设置"));
    expect(ReportPrinter::loadPageLayout(99, settings).pageSize().id() == QPageSize::A4,
           QStringLiteral("没设过的报表用 A4"));

    ReportDocument once = loaded;
    once.setPrintCopies(1);
    const int onePage = printToPdf(once, dir + QStringLiteral("/one.pdf"), settings, &error);
    const int twoPages = printToPdf(loaded, dir + QStringLiteral("/two.pdf"), settings, &error);
    expect(onePage > 0 && twoPages == 2 * onePage,
           QStringLiteral("两份的页数是一份的两倍：%1、%2 %3").arg(onePage).arg(twoPages).arg(error));
}

void checkAutoPrint(arp::db::Database *db, QSettings *settings, const QString &dir)
{
    const QString output = dir + QStringLiteral("/auto");
    QDir().mkpath(output);
    QStringList messages;
    ReportAutoPrinter printer(db);
    printer.setSettings(settings);
    printer.setPdfDirectory(output);
    /* 月报的打印时刻是 1 月 1 日 8:30，早就过了：第一次检查就补打上个月。日报要等到 8 点。 */
    expect(printer.checkNow(at(2026, 1, 11, 7, 59), &messages) == 1
               && QFile::exists(output + QStringLiteral("/report-3-20251201.pdf"))
               && !QFile::exists(output + QStringLiteral("/report-1-20260110.pdf")),
           QStringLiteral("7:59 只补打上个月的月报，日报不到时间：") + messages.join(QLatin1Char(';')));
    expect(printer.checkNow(at(2026, 1, 11, 8, 0), &messages) == 1
               && QFile::exists(output + QStringLiteral("/report-1-20260110.pdf"))
               && !QFile::exists(output + QStringLiteral("/report-2-20260110.pdf")),
           QStringLiteral("8 点打前一天的日报，手动日报不打：") + messages.join(QLatin1Char(';')));
    expect(pdfPages(output + QStringLiteral("/report-1-20260110.pdf")) > 0, QStringLiteral("打出来的 PDF 有页"));
    expect(printer.checkNow(at(2026, 1, 11, 9, 0), &messages) == 0, QStringLiteral("同一进程不重打"));

    ReportAutoPrinter restarted(db);
    restarted.setSettings(settings);
    restarted.setPdfDirectory(output);
    expect(restarted.checkNow(at(2026, 1, 11, 10, 0), &messages) == 0, QStringLiteral("重启后看存档不重打"));
    expect(restarted.checkNow(at(2026, 1, 12, 8, 1), &messages) == 1
               && QFile::exists(output + QStringLiteral("/report-1-20260111.pdf")),
           QStringLiteral("第二天 8 点打 1 月 11 日"));
    arp::report::ReportArchive archive(db);
    QList<arp::report::WEBREPORT> archives;
    QString error;
    expect(archive.listArchives(1, &archives, &error) && archives.size() == 2
               && archives.first().DATE_BEGIN == at(2026, 1, 11, 0) && archives.first().ERRCODE == 0,
           QStringLiteral("每次自动打印都存一份完整的运行结果"));

    /* 打印失败：给操作员的只有业务说法，底层原文只进日志。PDF 写进不存在的目录，打印必然失败。 */
    ReportAutoPrinter broken(db);
    broken.setSettings(settings);
    broken.setPdfDirectory(dir + QStringLiteral("/no-such-dir"));
    QStringList failures;
    expect(broken.checkNow(at(2026, 1, 14, 8, 0), &failures) == 0
               && failures.join(QLatin1Char(';'))
                      .contains(QStringLiteral("自动打印失败：打印机不可用"))
               && !failures.join(QLatin1Char(';')).contains(QStringLiteral("no-such-dir")),
           QStringLiteral("打印失败只报业务说法：") + failures.join(QLatin1Char(';')));

    /* 计算出错：登记表读不出来，报表算不下去。不打、不存档，界面只给业务说法，底层原文只进日志。
     * 临时把登记表改名，核对完改回来。 */
    ReportAutoPrinter calc(db);
    calc.setSettings(settings);
    calc.setPdfDirectory(output);
    QStringList calcShown;
    QObject::connect(&calc, &ReportAutoPrinter::reportFailed,
                     [&calcShown](qint64, const QString &message) { calcShown.append(message); });
    QStringList calcMessages;
    g_warnings.clear();
    const QtMessageHandler previous = qInstallMessageHandler(captureWarning);
    expect(db->exec(QStringLiteral("ALTER TABLE HTDAYSTORE RENAME TO HTDAYSTORE_OFF"), &error),
           QStringLiteral("临时改名登记表：") + error);
    const int calcPrinted = calc.checkNow(at(2026, 1, 15, 8, 0), &calcMessages);
    expect(db->exec(QStringLiteral("ALTER TABLE HTDAYSTORE_OFF RENAME TO HTDAYSTORE"), &error),
           QStringLiteral("改回登记表：") + error);
    qInstallMessageHandler(previous);
    expect(calcPrinted == 0 && calcShown == (QStringList() << QStringLiteral("自动打印失败：计算出错")),
           QStringLiteral("计算出错不打印，只发业务说法：") + calcShown.join(QLatin1Char(';')));
    expect(!QFile::exists(output + QStringLiteral("/report-1-20260114.pdf")), QStringLiteral("计算出错的报表没有打出 PDF"));
    expect(archive.listArchives(1, &archives, &error) && archives.size() == 2,
           QStringLiteral("计算出错的报表不存档"));
    expect(g_warnings.join(QLatin1Char('\n')).contains(QStringLiteral("HTDAYSTORE"))
               && !calcShown.join(QLatin1Char(';')).contains(QStringLiteral("HTDAYSTORE")),
           QStringLiteral("计算的底层原文只进日志，界面没有"));

    expect(!ReportAutoPrinter::isEnabledOnThisMachine(settings), QStringLiteral("本机缺省不承担自动打印"));
    ReportAutoPrinter::setEnabledOnThisMachine(true, settings);
    expect(ReportAutoPrinter::isEnabledOnThisMachine(settings), QStringLiteral("打开本机的自动打印"));
}

/* 报表清单读不出来：界面只提示一次，连续失败不重发，读成功后复位，恢复后再失败再提示。
 * 用另一个连接到同一库文件的会话，关了再开。 */
void checkListFailure(const QString &ini, QSettings *settings, const QString &dir)
{
    arp::db::Database spare;
    QString error;
    expect(spare.loadFromIni(ini, &error) && spare.open(&error), QStringLiteral("另开一个库连接：") + error);
    QDir().mkpath(dir + QStringLiteral("/list"));
    ReportAutoPrinter flaky(&spare);
    flaky.setSettings(settings);
    flaky.setPdfDirectory(dir + QStringLiteral("/list"));
    QList<qint64> shownIds;
    QStringList shown;
    QObject::connect(&flaky, &ReportAutoPrinter::reportFailed, [&shownIds, &shown](qint64 id, const QString &message) {
        shownIds.append(id);
        shown.append(message);
    });
    QStringList messages;
    g_warnings.clear();
    const QtMessageHandler previous = qInstallMessageHandler(captureWarning);

    spare.close();
    expect(flaky.checkNow(at(2026, 1, 11, 9, 0), &messages) == 0
               && shown == (QStringList() << QStringLiteral("自动打印失败：读取报表清单失败"))
               && shownIds == (QList<qint64>() << 0),
           QStringLiteral("清单读不出来只提示一次，编号为 0：") + shown.join(QLatin1Char(';')));
    expect(flaky.checkNow(at(2026, 1, 11, 9, 1), &messages) == 0 && shown.size() == 1,
           QStringLiteral("连续失败不重复提示"));
    expect(spare.open(&error) && flaky.checkNow(at(2026, 1, 11, 9, 2), &messages) == 0 && shown.size() == 1,
           QStringLiteral("恢复后读成功，不提示：") + error);
    spare.close();
    expect(flaky.checkNow(at(2026, 1, 11, 9, 3), &messages) == 0 && shown.size() == 2,
           QStringLiteral("恢复后再失败，再提示一次"));
    qInstallMessageHandler(previous);
    expect(g_warnings.join(QLatin1Char('\n')).contains(QStringLiteral("底层原文"))
               && !shown.join(QLatin1Char(';')).contains(QStringLiteral("底层原文")),
           QStringLiteral("清单的底层原文只进日志，界面没有"));
}

void checkPage(arp::db::Database *db, QSettings *settings, const QString &dir)
{
    arp::report::ReportPage page(arp::report::ReportPage::Role::Viewer);
    page.setDatabase(db);
    page.setSettings(settings);
    QString error;
    expect(page.openReport(1, &error) && page.runReport(QDate(2026, 1, 10), &error),
           QStringLiteral("报表页打开并运行：") + error);
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(dir + QStringLiteral("/page.pdf"));
    page.preparePrinter(&printer);
    expect(printer.copyCount() == 2 && printer.pageLayout().orientation() == QPageLayout::Landscape
               && printer.docName() == QStringLiteral("自动日报 2026-01-10"),
           QStringLiteral("报表页准备的打印机：两份、横向、文档名带周期（实际 copies=%1 orientation=%2 doc=%3）")
               .arg(printer.copyCount())
               .arg(static_cast<int>(printer.pageLayout().orientation()))
               .arg(printer.docName()));
    expect(page.printTo(&printer, &error) && pdfPages(dir + QStringLiteral("/page.pdf")) > 0,
           QStringLiteral("报表页打印：") + error);
}

} // namespace

int main(int argc, char **argv)
{
    /* 先解析选项再建 QApplication：--help、--version 在没有显示的机器上也能用。 */
    arp::core::Cli cli(kProgram, "用法：arp_report_print_check <arp_db_sqlite 驱动> <01_schema.sql>\n"
                                 "核对报表打印与定时自动打印，输出到 PDF，不用真实打印机。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() != 2) {
        std::fprintf(stderr, "%s: 需要两个参数：驱动路径和建库脚本，用 --help 查看用法\n", kProgram);
        return arp::core::kExitUsage;
    }
    QApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    QTemporaryDir dir;
    arp::db::Database db;
    QString error;
    if (!dir.isValid()
        || !buildDatabase(args.at(args.size() - 2), args.at(args.size() - 1), dir.path(), &db, &error)) {
        errorStream() << kProgram << QStringLiteral(": 建临时库失败：") << error << "\n";
        return 1;
    }
    {
        QSettings settings(dir.path() + QStringLiteral("/local.ini"), QSettings::IniFormat);
        checkSettings(&db, &settings, dir.path());
        checkAutoPrint(&db, &settings, dir.path());
        checkListFailure(dir.path() + QStringLiteral("/print.ini"), &settings, dir.path());
        checkPage(&db, &settings, dir.path());
    }
    db.close();
    if (g_failures > 0) {
        errorStream() << kProgram << ": " << g_failures << QStringLiteral(" 项失败，共 ") << g_checks << QStringLiteral(" 项\n");
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
