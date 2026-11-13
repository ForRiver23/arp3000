/*
 * arp_report_page_check：报表页的自检。
 *   arp_report_page_check --check <arp_db_sqlite> <01_schema.sql>
 *     在临时 SQLite 库上走一遍报表页的数据流后自己退出：新建日报、从 HTDAYSTORE 读登记、
 *     铺信号与时间轴、在格里写公式、保存（新报表 INSERT）、清单刷新、打开、运行读历史、
 *     另存为、超长内容拒绝保存、删除；全程不弹对话框（调用页面的无对话框接口）。
 *   arp_report_page_check <arp_db_sqlite> <01_schema.sql>
 *     同样的合成库，打开报表页窗口供手工查看，关窗口退出。
 * 合成数据：登记与曲线都是测试名和测试值，日期取 2026 年 1 月。
 */

#include "arp/core/cli.h"
#include "arp/db/database.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/hisstore/store_units.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"
#include "arp/report/report_grid_model.h"
#include "arp/report/report_page.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QDateTime>
#include <QFile>
#include <QMainWindow>
#include <QSignalSpy>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTime>

#include <cstdio>

namespace {

using arp::report::HTDAYSTORE;
using arp::report::ReportGridModel;
using arp::report::ReportPage;

const char kProgram[] = "arp_report_page_check";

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

bool buildDatabase(const QString &driver, const QString &schema, const QString &dir,
                   arp::db::Database *db, QString *error)
{
    const QString ini = dir + QStringLiteral("/page.ini");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, dir + QStringLiteral("/page.sqlite"))
                   .toUtf8());
    file.close();
    int statements = 0;
    if (!db->loadFromIni(ini, error) || !db->open(error) || !db->execScript(schema, &statements, error)
        || !db->exec(QStringLiteral("INSERT INTO HTDAYSTORE (ID, SIGTYPE, SIGID, SIGNAME, STOREMODE, STOREPERIOD, "
                                    "SITENAME, BAYNAME, EQUIPNAME) VALUES (1, 1, 11, '测试遥测', 1, 60, "
                                    "'测试站', '测试间隔', '测试设备')"),
                     error)
        || !db->exec(QStringLiteral("INSERT INTO HTDAYSTORE (ID, SIGTYPE, SIGID, SIGNAME, STOREMODE, STOREPERIOD, "
                                    "SITENAME, BAYNAME, EQUIPNAME) VALUES (2, 3, 21, '测试遥脉', 1, 60, "
                                    "'测试站', '测试间隔', '测试设备')"),
                     error)) {
        return false;
    }
    /* 1 月 10 日：遥测 h 时为 100+h，遥脉表底每小时加 10。 */
    arp::hisstore::RelationalBackend backend(db);
    for (int day = 10; day <= 11; ++day) {
        arp::hisstore::Segment analog;
        analog.linkId = 1;
        analog.storeMode = arp::hisstore::kStoreMinute;
        analog.startMs = QDateTime(QDate(2026, 1, day), QTime(0, 0)).toMSecsSinceEpoch();
        analog.periodMs = 3600000;
        arp::hisstore::Segment energy = analog;
        energy.linkId = 2;
        energy.energy = true;
        for (int hour = 0; hour < 24; ++hour) {
            const qint64 at = analog.startMs + hour * analog.periodMs;
            analog.points.append(arp::hisstore::HistoryPoint(at, (day - 9) * 100.0 + hour, 0));
            energy.points.append(arp::hisstore::HistoryPoint(at, ((day - 10) * 24 + hour) * 10.0, 0));
        }
        if (!backend.writeSegment(analog, error) || !backend.writeSegment(energy, error)) {
            return false;
        }
    }
    return true;
}

QString shown(ReportPage *page, int row, int col)
{
    return page->gridModel()->index(row, col).data(Qt::DisplayRole).toString();
}

void runChecks(ReportPage *page, arp::db::Database *db)
{
    using namespace arp::report;
    QString error;
    expect(page->reportList().isEmpty(), QStringLiteral("空库的报表清单为空"));
    QSignalSpy modified(page, SIGNAL(modifiedChanged(bool)));

    page->newReport(kReportTypeDaily);
    const ReportDocument *doc = page->document();
    expect(doc->rowCount() == 26 && doc->cellAt(1, 0).cellType == kCellTypeTimeLabel
               && doc->cellAt(24, 0).offsetTime == 23 && doc->timeAxisOrientation() == kTimeAxisVertical,
           QStringLiteral("新建日报的起始版面：纵向时间轴，A2～A25 是 0～23 时"));
    expect(page->isModified() && page->pageTitle().endsWith(QLatin1Char('*')),
           QStringLiteral("新建的报表算未保存"));

    QList<HTDAYSTORE> registrations;
    expect(page->registrations(&registrations, &error) && registrations.size() == 2,
           QStringLiteral("从 HTDAYSTORE 读出 2 条登记：") + error);
    QList<HTDAYSTORE> analog;
    analog << registrations.at(0);
    QList<HTDAYSTORE> energy;
    energy << registrations.at(1);
    expect(page->mapSignals(QRect(1, 1, 1, 24), analog, kValueTypeRealtime) == 24,
           QStringLiteral("一个遥测铺满 B2～B25"));
    expect(page->mapSignals(QRect(2, 1, 1, 24), energy, kValueTypeSum) == 24,
           QStringLiteral("一个遥脉铺满 C2～C25"));
    expect(page->mapSignals(QRect(1, 25, 1, 1), analog, kValueTypeMax) == 1, QStringLiteral("合计行 B26 取最大"));
    expect(doc->cellAt(5, 1).linkId == 1 && doc->cellAt(5, 1).signalName == QStringLiteral("测试遥测")
               && doc->cellAt(5, 1).bayName == QStringLiteral("测试间隔") && doc->cellAt(5, 2).linkId == 2,
           QStringLiteral("铺的是登记里的真信号（旧实现填的是编出来的 1000+i）"));
    ReportGridModel *model = page->gridModel();
    expect(model->setData(model->index(25, 2), QStringLiteral("=SUM(C2:C25)")), QStringLiteral("格里写公式"));
    expect(model->setData(model->index(0, 1), QStringLiteral("遥测")), QStringLiteral("格里写表头"));
    expect(page->fillTimeAxis(QRect(4, 1, 1, 3)) == 3 && doc->cellAt(3, 4).offsetTime == 2,
           QStringLiteral("选区设为时间轴"));

    expect(page->saveReport(&error), QStringLiteral("保存新报表：") + error);
    const qint64 reportId = doc->meta().REPORTID;
    expect(reportId == 1 && !page->isModified() && page->reportList().size() == 1,
           QStringLiteral("保存后有编号、清单刷新、不再是未保存"));
    expect(!modified.isEmpty() && !modified.last().at(0).toBool(), QStringLiteral("modifiedChanged 发出了保存后的状态"));

    page->newReport(kReportTypeMonthly);
    expect(page->document()->reportType() == kReportTypeMonthly, QStringLiteral("换成新月报"));
    expect(page->openReport(reportId, &error), QStringLiteral("打开报表：") + error);
    doc = page->document();
    expect(doc->cellAt(5, 1).cellType == kCellTypeSignal && doc->cellAt(25, 2).formula == QStringLiteral("=SUM(C2:C25)")
               && doc->cellAt(0, 1).text == QStringLiteral("遥测") && doc->cellAt(3, 4).cellType == kCellTypeTimeLabel
               && !page->isModified(),
           QStringLiteral("打开后设计内容齐全"));

    expect(page->runReport(QDate(2026, 1, 10), &error), QStringLiteral("运行：") + error);
    expect(!page->isEditMode() && model->mode() == ReportGridModel::RunMode, QStringLiteral("运行后切到运行模式"));
    expect(shown(page, 1, 0) == QStringLiteral("00:00") && shown(page, 1, 1) == QStringLiteral("100.00")
               && shown(page, 24, 1) == QStringLiteral("123.00"),
           QStringLiteral("时间与时刻值来自历史：") + shown(page, 1, 1));
    expect(shown(page, 3, 2) == QStringLiteral("10.00") && shown(page, 25, 1) == QStringLiteral("123.00"),
           QStringLiteral("小时电量与全天最大"));
    expect(shown(page, 25, 2) == QStringLiteral("240.0"), QStringLiteral("公式对小时电量求和：") + shown(page, 25, 2));
    qint64 archiveId = 0;
    expect(page->archiveRun(&archiveId, &error) && archiveId == 1
               && page->exportTitle() == QStringLiteral("新建日报 2026-01-10"),
           QStringLiteral("运行结果存进 WEBREPORT，导出标题带周期：") + error);

    page->setEditMode();
    expect(page->saveReportAs(QStringLiteral("复制日报"), &error), QStringLiteral("另存为：") + error);
    expect(page->document()->meta().REPORTID == 2 && page->reportList().size() == 2
               && page->pageTitle() == QStringLiteral("复制日报"),
           QStringLiteral("另存为得到第二张报表"));

    expect(model->setData(model->index(0, 2), QString(60, QChar(0x5b57))), QStringLiteral("写一段 60 字的表头"));
    expect(!page->saveReport(&error) && error.contains(QStringLiteral("最多 50 个字")) && page->isModified(),
           QStringLiteral("超长内容拒绝保存，仍是未保存"));
    expect(page->deleteReport(&error), QStringLiteral("删除：") + error);
    expect(page->reportList().size() == 1 && page->reportList().first().REPORTID == 1,
           QStringLiteral("删除后清单只剩第一张"));
    QList<arp::DbRow> rows;
    expect(db->queryRows(QStringLiteral("SELECT COUNT(*) FROM CELLINFOU WHERE REPORTID = 2"), QList<arp::DbParam>(),
                         &rows, &error)
               && rows.size() == 1 && rows.at(0).at(0).text() == QStringLiteral("0"),
           QStringLiteral("删除后库里没有第二张的单元格"));

    ReportPage offline;
    expect(offline.reportList().isEmpty() && !offline.saveReport(&error), QStringLiteral("没有配置库时保存报错不崩"));
    expect(!offline.archiveRun(&archiveId, &error), QStringLiteral("没运行过不能存档"));
}

} // namespace

int main(int argc, char **argv)
{
    /* 先解析选项再建 QApplication：--help、--version 在没有显示的机器上也能用。 */
    arp::core::Cli cli(kProgram, "用法：arp_report_page_check [--check] <arp_db_sqlite 驱动> <01_schema.sql>\n"
                                 "--check 时自动核对后退出；不给时打开报表页窗口供手工查看。");
    cli.addOption("check", false, "自动核对报表页的数据流后退出");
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
    arp::ui::Palette::applyPaper(&app);
    if (!cli.has("check")) {
        QMainWindow window;
        window.setCentralWidget(arp::report::createReportPage(&window, &db));
        window.resize(1200, 760);
        window.show();
        return app.exec();
    }
    {
        ReportPage page;
        page.setDatabase(&db);
        page.resize(1200, 760);
        runChecks(&page, &db);
    }
    db.close();
    if (g_failures > 0) {
        errorStream() << kProgram << ": " << g_failures << QStringLiteral(" 项失败，共 ") << g_checks << QStringLiteral(" 项\n");
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
