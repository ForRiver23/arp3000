/*
 * arp_report_page_check：报表页的自检。
 *   arp_report_page_check --check <arp_db_sqlite> <01_schema.sql>
 *     在临时 SQLite 库上走一遍报表页的数据流后自己退出：新建日报、从 HTDAYSTORE 读登记、
 *     铺信号与时间轴、在格里写公式、保存（新报表 INSERT）、清单刷新、打开、运行读历史、
 *     另存为、超长内容拒绝保存、删除；全程不弹对话框（调用页面的无对话框接口）。
 *     另核对报表窗口（docs/ui/rpt-window.md）：缺省查看、设计要放开才能进、换日期不自动运行、
 *     前后翻周期、运行后标题带周期和缺数一行、存档清单与打开存档、公式栏、撤销重做、运行试算不改
 *     设计内容、选信号窗的树（类型过滤、搜索、勾选顺序）。--snap <目录> 另存几张截图。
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
#include "signal_picker_dialog.h"

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QItemSelection>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QSignalSpy>
#include <QSpinBox>
#include <QString>
#include <QStringList>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTextStream>
#include <QTime>
#include <QToolButton>
#include <QUndoStack>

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

    /* 超 50 字符的公式经 REPORTFILEINFOU 可保存并完整读回，合并单元格和清空绑定同步生效。 */
    const QString longFormula = QStringLiteral(
        "=IF(ISNUMBER(B2), ROUND(SUM(B2:B25)/COUNT(B2:B25), 2), \"*\")");
    expect(longFormula.size() > 50 && model->setData(model->index(0, 3), longFormula),
           QStringLiteral("写入超过 50 字符的公式"));
    expect(page->mergeSelection(QRect(0, 0, 2, 1)), QStringLiteral("合并 A1:B1"));
    expect(page->saveReport(&error), QStringLiteral("含长公式与合并格的报表保存成功：") + error);
    expect(page->openReport(2, &error) && page->document()->cellAt(0, 3).formula == longFormula
               && page->document()->spanAt(0, 0).colSpan == 2,
           QStringLiteral("重开后完整还原长公式与合并格"));
    page->setEditMode();
    expect(page->unmergeSelection(QRect(0, 0, 2, 1)) && page->document()->mergedRanges().isEmpty(),
           QStringLiteral("拆分合并格"));
    expect(page->clearSelectionBindings(QRect(3, 0, 1, 1)) == 1
               && page->document()->cellAt(0, 3).formula.isEmpty(),
           QStringLiteral("批量清空选区绑定"));
    page->document()->meta().REPORTNAME = QStringLiteral("   ");
    expect(!page->saveReport(&error) && page->isModified(),
           QStringLiteral("空报表名拒绝保存，仍是未保存"));
    page->document()->meta().REPORTNAME = QStringLiteral("复制日报");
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

/* 报表窗口：查看、设计两态，日期，存档，公式栏，撤销，试算，选信号窗。在 runChecks 之后跑：库里有
 * 报表 1 和它的一份存档。 */
void runWindowChecks(arp::db::Database *db, const QString &snapDir)
{
    using namespace arp::report;
    QString error;
    ReportPage page;
    page.resize(1500, 900);
    page.setDatabase(db);
    expect(!page.isEditMode(), QStringLiteral("报表窗口缺省是查看"));
    expect(page.openReport(1, &error) && !page.isEditMode() &&
               page.headingText() == QStringLiteral("新建日报") &&
               page.runSummary().contains(QStringLiteral("点「运行」")),
           QStringLiteral("打开报表还在查看，标题是报表名，提示点运行：") + page.headingText());
    page.setDesignAllowed(false);
    QToolButton *design = page.findChild<QToolButton *>(QStringLiteral("report.design"));
    page.setEditMode();
    expect(design != nullptr && !design->isEnabled() && !page.isEditMode(),
           QStringLiteral("不放开设计时进不了设计"));

    page.setRunDate(QDate(2026, 1, 10));
    page.stepPeriod(1);
    expect(page.runDate() == QDate(2026, 1, 11) && page.headingText() == QStringLiteral("新建日报"),
           QStringLiteral("往后翻一天，不自动运行"));
    page.stepPeriod(-1);
    expect(page.runReport(page.runDate(), &error) &&
               page.headingText() == QStringLiteral("新建日报 2026-01-10") &&
               page.runSummary().contains(QStringLiteral("运行于")),
           QStringLiteral("点运行后标题带周期，下面写运行时间：") + page.runSummary());

    const int before = page.archives().size();
    qint64 archiveId = 0;
    expect(before == 1 && page.archiveRun(&archiveId, &error) && page.archives().size() == 2 &&
               page.archives().first().ID == archiveId,
           QStringLiteral("存档清单：原有一份，存档后两份、新的在前：%1").arg(before));
    QTextBrowser *archiveView = page.findChild<QTextBrowser *>(QStringLiteral("report.archiveView"));
    expect(page.openArchive(archiveId, &error) && page.showingArchive() &&
               page.headingText().endsWith(QStringLiteral("（存档）")) && archiveView != nullptr &&
               archiveView->toPlainText().contains(QStringLiteral("100.00")),
           QStringLiteral("打开存档只读显示：") + page.headingText() + error);
    QListWidget *archiveList = page.findChild<QListWidget *>(QStringLiteral("report.archives"));
    expect(archiveList != nullptr && archiveList->currentRow() == 0,
           QStringLiteral("存档表里选中正在看的那份"));
    if (!snapDir.isEmpty()) {
        expect(page.grab().save(QDir(snapDir).filePath(QStringLiteral("report-archive.png"))),
               QStringLiteral("存截图：存档"));
    }
    expect(page.runReport(page.runDate(), &error) && !page.showingArchive() &&
               archiveList->selectedItems().isEmpty(),
           QStringLiteral("再运行回到报表，存档表不再选中"));
    if (!snapDir.isEmpty()) {
        expect(page.grab().save(QDir(snapDir).filePath(QStringLiteral("report-view.png"))),
               QStringLiteral("存截图：查看"));
    }

    page.setDesignAllowed(true);
    page.setEditMode();
    expect(page.isEditMode() && design->isEnabled(), QStringLiteral("放开后进设计"));
    QTableView *table = page.findChild<QTableView *>(QStringLiteral("ReportTable"));
    QLineEdit *formula = page.findChild<QLineEdit *>(QStringLiteral("report.formula"));
    table->setCurrentIndex(page.gridModel()->index(0, 3));
    formula->setText(QStringLiteral("=1+1"));
    emit formula->returnPressed();
    const int steps = page.undoStack()->count();
    expect(page.document()->cellAt(0, 3).formula == QStringLiteral("=1+1") && steps >= 1 &&
               page.isModified(),
           QStringLiteral("公式栏写进单元格，记一条撤销"));
    page.undoStack()->undo();
    expect(page.document()->cellAt(0, 3).formula.isEmpty(), QStringLiteral("撤销公式"));
    page.undoStack()->redo();
    expect(page.document()->cellAt(0, 3).formula == QStringLiteral("=1+1"), QStringLiteral("重做公式"));

    table->setCurrentIndex(page.gridModel()->index(1, 1));
    expect(!formula->isEnabled() && formula->text().isEmpty() &&
               formula->placeholderText().contains(QStringLiteral("铺信号")),
           QStringLiteral("信号格不在公式栏改，提示从哪里换：") + formula->placeholderText());
    const QString designBefore = page.gridModel()->index(1, 1).data().toString();
    expect(page.trialRun(&error) && page.trialText(1, 1) == QStringLiteral("100.00") &&
               page.undoStack()->count() == steps && page.isEditMode() &&
               page.gridModel()->index(1, 1).data().toString() == designBefore,
           QStringLiteral("试算的结果只在属性栏，设计内容和撤销栈不变：") + page.trialText(1, 1));
    if (!snapDir.isEmpty()) {
        table->selectionModel()->select(page.gridModel()->index(1, 1), QItemSelectionModel::Select);
        expect(page.grab().save(QDir(snapDir).filePath(QStringLiteral("report-design.png"))),
               QStringLiteral("存截图：设计"));
    }

    // 多选：属性栏只留取值和小数位，小数位一次改到选中的每个信号格，记一条撤销。
    QComboBox *cellType = page.findChild<QComboBox *>(QStringLiteral("report.cellType"));
    QSpinBox *decimals = page.findChild<QSpinBox *>(QStringLiteral("report.decimals"));
    table->setCurrentIndex(page.gridModel()->index(1, 1));
    table->selectionModel()->select(
        QItemSelection(page.gridModel()->index(1, 1), page.gridModel()->index(2, 2)),
        QItemSelectionModel::ClearAndSelect);
    const int batchBefore = page.undoStack()->count();
    decimals->setValue(4);
    bool allFour = true;
    for (int r = 1; r <= 2; ++r) {
        for (int c = 1; c <= 2; ++c) {
            allFour = allFour && page.document()->cellAt(r, c).decimalPlaces == 4;
        }
    }
    expect(cellType != nullptr && !cellType->isVisibleTo(&page) && allFour &&
               page.undoStack()->count() == batchBefore + 1,
           QStringLiteral("多选时一起改小数位"));
    page.undoStack()->undo();
    expect(page.document()->cellAt(2, 2).decimalPlaces != 4, QStringLiteral("撤销一起改的小数位"));
    expect(table->columnWidth(1) > table->columnWidth(6),
           QStringLiteral("列宽按内容量：信号列比空列宽"));

    QToolButton *sideToggle = page.findChild<QToolButton *>(QStringLiteral("report.sideToggle"));
    QWidget *side = page.findChild<QWidget *>(QStringLiteral("ReportSide"));
    sideToggle->click();
    const bool collapsed = !side->isVisibleTo(&page);
    sideToggle->click();
    expect(collapsed && side->isVisibleTo(&page), QStringLiteral("左栏可以收起再打开"));

    QList<HTDAYSTORE> registrations;
    page.registrations(&registrations, &error);
    SignalPickerDialog picker(registrations);
    expect(picker.visiblePoints() == 1, QStringLiteral("选信号窗缺省只列分钟级遥测"));
    picker.setFilterText(QStringLiteral("没有这个"));
    expect(picker.visiblePoints() == 0, QStringLiteral("搜索不到时树里没有点"));
    picker.setFilterText(QString());
    picker.check(2, true);
    picker.check(1, true);
    picker.moveSelected(1, -1);
    expect(picker.selected().size() == 2 && picker.selected().first().ID == 1 &&
               picker.decimals() == 1,
           QStringLiteral("勾选两点、调换顺序，缺省小数位 1"));
    if (!snapDir.isEmpty()) {
        picker.resize(picker.sizeHint().expandedTo(QSize(900, 520)));
        expect(picker.grab().save(QDir(snapDir).filePath(QStringLiteral("report-picker.png"))),
               QStringLiteral("存截图：选信号"));
    }
}

} // namespace

int main(int argc, char **argv)
{
    /* 先解析选项再建 QApplication：--help、--version 在没有显示的机器上也能用。 */
    arp::core::Cli cli(kProgram, "用法：arp_report_page_check [--check] <arp_db_sqlite 驱动> <01_schema.sql>\n"
                                 "--check 时自动核对后退出；不给时打开报表页窗口供手工查看。");
    cli.addOption("check", false, "自动核对报表页的数据流后退出");
    cli.addOption("snap", true, "与 --check 同用：在这个目录另存报表窗口的截图");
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
    const QString snapDir = QString::fromStdString(cli.value("snap"));
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
    }
    runWindowChecks(&db, snapDir);
    db.close();
    if (g_failures > 0) {
        errorStream() << kProgram << ": " << g_failures << QStringLiteral(" 项失败，共 ") << g_checks << QStringLiteral(" 项\n");
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
