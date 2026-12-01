/*
 * arp_report_page_check：报表页的自检。
 *   arp_report_page_check --check <arp_db_sqlite> <01_schema.sql>
 *     在临时 SQLite 库上走一遍报表页的数据流后自己退出：编辑态新建日报、从 HTDAYSTORE 读登记、
 *     信号关联与时间关联、在格里写公式、保存（新报表 INSERT）、打开、另存为、超长内容拒绝保存；
 *     运行态清单、打开、运行读历史、存档；全程不弹对话框（调用页面的无对话框接口）。
 *     另核对运行态与编辑态分开（docs/ui/rpt-window.md 第 2 节）：运行态改不了格、没有设计的按钮，
 *     编辑态没有运行、打印、存档；运行前从库里重读定义，编辑态存的修改下一次运行就生效；编辑态
 *     只读、外框接管保存撤销；模板（第 3 节）：打开内置模板、存成库里的模板、报表另存为模板、
 *     按模板新建报表运行后标题和查询时段。报表窗口：换日期不自动运行、前后翻周期、运行后标题带
 *     周期和缺数一行、存档清单与打开存档、公式栏、撤销重做、运行试算不改设计内容、选信号窗的树
 *     （类型过滤、搜索、勾选顺序）。--snap <目录> 另存几张截图。
 *   arp_report_page_check [--design] <arp_db_sqlite> <01_schema.sql>
 *     同样的合成库，打开报表页窗口供手工查看（缺省运行态，--design 编辑态），关窗口退出。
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
#include "arp/report/report_source_panel.h"
#include "arp/report/report_page.h"
#include "arp/report/report_repository.h"
#include "arp/report/report_template.h"
#include "arp/ui/palette.h"
#include "signal_picker_dialog.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QHeaderView>
#include <QItemSelection>
#include <QKeySequence>
#include <QLineEdit>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QListWidget>
#include <QMainWindow>
#include <QMimeData>
#include <QPoint>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QSplitter>
#include <QString>
#include <QStringList>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QTextStream>
#include <QTime>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUndoStack>

#include <cstdio>
#include <memory>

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

/* 编辑态的数据流：新建、信号关联、时间关联、公式、保存、打开、另存为、长公式与合并格、拒绝保存。 */
void runDesignChecks(ReportPage *page, arp::db::Database *db)
{
    using namespace arp::report;
    QString error;
    QSignalSpy modified(page, SIGNAL(modifiedChanged(bool)));

    page->newReport(ReportDocument::startingLayout(kReportTypeDaily, QStringLiteral("新建日报")));
    const ReportDocument *doc = page->document();
    expect(doc->rowCount() == 26 && doc->cellAt(1, 0).cellType == kCellTypeTimeLabel
               && doc->cellAt(24, 0).offsetTime == 23 && doc->timeAxisOrientation() == kTimeAxisVertical,
           QStringLiteral("新建日报的起始版面：纵向时间轴，A2～A25 是 0～23 时"));
    expect(page->isModified() && page->pageTitle() == QStringLiteral("新建日报"),
           QStringLiteral("新建的报表算未保存，页签名不带修改记号（由外框加）"));

    QList<HTDAYSTORE> registrations;
    expect(page->registrations(&registrations, &error) && registrations.size() == 2,
           QStringLiteral("从 HTDAYSTORE 读出 2 条登记：") + error);
    QList<HTDAYSTORE> analog;
    analog << registrations.at(0);
    QList<HTDAYSTORE> energy;
    energy << registrations.at(1);
    expect(page->mapSignals(QRect(1, 1, 1, 24), analog, kValueTypeRealtime) == 24,
           QStringLiteral("一个遥测关联满 B2～B25"));
    expect(page->mapSignals(QRect(2, 1, 1, 24), energy, kValueTypeSum) == 24,
           QStringLiteral("一个遥脉关联满 C2～C25"));
    expect(page->mapSignals(QRect(1, 25, 1, 1), analog, kValueTypeMax) == 1, QStringLiteral("合计行 B26 取最大"));
    expect(doc->cellAt(5, 1).linkId == 1
               && doc->cellAt(5, 1).signalName == QStringLiteral("测试遥测")
               && doc->cellAt(5, 1).bayName == QStringLiteral("测试间隔")
               && doc->cellAt(5, 2).linkId == 2,
           QStringLiteral("关联的是登记里的真信号（旧实现填的是编出来的 1000+i）"));
    ReportGridModel *model = page->gridModel();
    expect(model->setData(model->index(25, 2), QStringLiteral("=SUM(C2:C25)")), QStringLiteral("格里写公式"));
    expect(model->setData(model->index(0, 1), QStringLiteral("遥测")), QStringLiteral("格里写表头"));
    expect(page->fillTimeAxis(QRect(4, 1, 1, 3)) == 3 && doc->cellAt(3, 4).offsetTime == 2,
           QStringLiteral("选区设为时间轴"));

    expect(page->saveReport(&error), QStringLiteral("保存新报表：") + error);
    const qint64 reportId = doc->meta().REPORTID;
    QList<ReportSummary> listed;
    expect(reportId == 1 && !page->isModified() && ReportRepository(db).listReports(&listed, &error)
               && listed.size() == 1,
           QStringLiteral("保存后有编号、库里有这张、不再是未保存"));
    expect(!modified.isEmpty() && !modified.last().at(0).toBool(), QStringLiteral("modifiedChanged 发出了保存后的状态"));

    page->newReport(ReportDocument::startingLayout(kReportTypeMonthly, QStringLiteral("新建月报")));
    expect(page->document()->reportType() == kReportTypeMonthly, QStringLiteral("换成新月报"));
    expect(page->openReport(reportId, &error), QStringLiteral("打开报表：") + error);
    doc = page->document();
    expect(doc->cellAt(5, 1).cellType == kCellTypeSignal
               && doc->cellAt(25, 2).formula == QStringLiteral("=SUM(C2:C25)")
               && doc->cellAt(0, 1).text == QStringLiteral("遥测")
               && doc->cellAt(3, 4).cellType == kCellTypeTimeLabel && !page->isModified()
               && model->mode() == ReportGridModel::EditMode,
           QStringLiteral("打开后设计内容齐全，网格还是设计内容"));

    expect(page->saveReportAs(QStringLiteral("复制日报"), &error), QStringLiteral("另存为：") + error);
    expect(
        page->document()->meta().REPORTID == 2 && page->pageTitle() == QStringLiteral("复制日报"),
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
    expect(page->unmergeSelection(QRect(0, 0, 2, 1)) && page->document()->mergedRanges().isEmpty(),
           QStringLiteral("拆分合并格"));
    expect(page->clearSelectionBindings(QRect(3, 0, 1, 1)) == 1
               && page->document()->cellAt(0, 3).formula.isEmpty(),
           QStringLiteral("批量清除选区关联"));
    page->document()->meta().REPORTNAME = QStringLiteral("   ");
    expect(!page->saveReport(&error) && page->isModified(),
           QStringLiteral("空报表名拒绝保存，仍是未保存"));
    expect(ReportRepository(db).deleteReport(2, &error), QStringLiteral("删除第二张：") + error);
    QList<arp::DbRow> rows;
    expect(db->queryRows(QStringLiteral("SELECT COUNT(*) FROM CELLINFOU WHERE REPORTID = 2"), QList<arp::DbParam>(),
                         &rows, &error)
               && rows.size() == 1 && rows.at(0).at(0).text() == QStringLiteral("0"),
           QStringLiteral("删除后库里没有第二张的单元格"));

    ReportPage offline(ReportPage::Role::Designer);
    expect(!offline.saveReport(&error), QStringLiteral("没有配置库时保存报错不崩"));
}

/* 运行态的数据流：清单、打开、运行读历史、存档。在 runDesignChecks 之后跑：库里有报表 1。 */
void runViewChecks(arp::db::Database *db)
{
    using namespace arp::report;
    QString error;
    ReportPage page(ReportPage::Role::Viewer);
    page.setDatabase(db);
    expect(page.reportList().size() == 1 && page.reportList().first().REPORTID == 1,
           QStringLiteral("运行态的清单里有编辑态存的那张"));
    expect(page.openReport(1, &error) && page.runReport(QDate(2026, 1, 10), &error),
           QStringLiteral("运行：") + error);
    ReportGridModel *model = page.gridModel();
    expect(model->mode() == ReportGridModel::RunMode, QStringLiteral("运行态的网格是运行结果"));
    expect(shown(&page, 1, 0) == QStringLiteral("00:00")
               && shown(&page, 1, 1) == QStringLiteral("100.00")
               && shown(&page, 24, 1) == QStringLiteral("123.00"),
           QStringLiteral("时间与时刻值来自历史：") + shown(&page, 1, 1));
    expect(shown(&page, 3, 2) == QStringLiteral("10.00")
               && shown(&page, 25, 1) == QStringLiteral("123.00"),
           QStringLiteral("小时电量与全天最大"));
    expect(shown(&page, 25, 2) == QStringLiteral("240.0"),
           QStringLiteral("公式对小时电量求和：") + shown(&page, 25, 2));
    qint64 archiveId = 0;
    expect(page.archiveRun(&archiveId, &error) && archiveId == 1
               && page.exportTitle() == QStringLiteral("新建日报 2026-01-10"),
           QStringLiteral("运行结果存进 WEBREPORT，导出标题带周期：") + error);
    ReportPage fresh(ReportPage::Role::Viewer);
    expect(!fresh.archiveRun(&archiveId, &error), QStringLiteral("没运行过不能存档"));

    // 同原报表工具的运行程序：树是 厂站 → 周期 → 报表，点开报表就召唤一次数据。
    ReportPage clicked(ReportPage::Role::Viewer);
    clicked.setDatabase(db);
    QTreeWidget *tree = clicked.findChild<QTreeWidget *>(QStringLiteral("ReportNav"));
    QTreeWidgetItem *item = nullptr;
    for (QTreeWidgetItemIterator it(tree); tree != nullptr && *it != nullptr; ++it) {
        if ((*it)->childCount() == 0 && (*it)->parent() != nullptr) {
            item = *it;
            break;
        }
    }
    expect(item != nullptr && item->parent()->text(0) == QStringLiteral("日报")
               && item->parent()->parent() != nullptr
               && item->parent()->parent()->parent() == nullptr,
           QStringLiteral("运行态的报表树：厂站 → 日报 → 报表"));
    if (item != nullptr) {
        QEventLoop wait;
        QObject::connect(&clicked, &ReportPage::runCompleted, &wait, &QEventLoop::quit);
        QTimer::singleShot(10000, &wait, &QEventLoop::quit);
        emit tree->itemClicked(item, 0);
        if (shown(&clicked, 1, 0).isEmpty()) {
            wait.exec();
        }
        expect(shown(&clicked, 1, 0) == QStringLiteral("00:00"),
               QStringLiteral("点开报表就召唤一次数据：") + shown(&clicked, 1, 0));
    }
}

/*
 * Excel 式的编辑（同原报表工具的 F1J 表格）：插入、删除行列，公式引用跟着改、删掉的写 #REF!，
 * 合并格、查询时段格跟着挪；剪贴板复制、粘贴整块（公式相对引用跟着挪、带 $ 的不动），别的程序的
 * 字按 Tab 分格；都能撤销。
 */
void runSheetChecks()
{
    using namespace arp::report;
    ReportDocument doc;
    doc.resize(6, 4);
    doc.cellAt(0, 0).text = QStringLiteral("标题");
    doc.cellAt(4, 1).cellType = kCellTypeFormula;
    doc.cellAt(4, 1).formula = QStringLiteral("=SUM(B1:B3)+C2*$A$1+LOG10(B2)");
    doc.mergeCells(QRect(0, 0, 4, 1));
    doc.setQueryRangeCell(1, 0);
    ReportPage page(ReportPage::Role::Designer);
    page.newReport(doc);
    page.setEditable(true);
    const ReportDocument *d = page.document();
    // C++11 函数实参求值顺序未定义：先执行增删行/粘贴，再在 expect 的说明串里读格内容，
    // 否则 GCC 按右到左先算 d->cellAt(6, 1) 会在扩行前越界段错误。
    const bool insertedRows = page.insertLines(true, 1, 2);
    expect(
        insertedRows && d->rowCount() == 8
            && d->cellAt(6, 1).formula == QStringLiteral("=SUM(B1:B5)+C4*$A$1+LOG10(B4)")
            && d->queryRangeCell() == QPoint(0, 3) && d->spanAt(0, 0).colSpan == 4,
        QStringLiteral("插入两行：引用和查询时段格跟着挪，区间撑大：")
            + (d->rowCount() > 6 ? d->cellAt(6, 1).formula : QString()));
    const bool removedRow = page.removeLines(true, 3, 1);
    expect(removedRow
               && d->cellAt(5, 1).formula == QStringLiteral("=SUM(B1:B4)+#REF!*$A$1+LOG10(#REF!)"),
           QStringLiteral("删掉一行：引用它的写 #REF!，区间缩小：")
               + (d->rowCount() > 5 ? d->cellAt(5, 1).formula : QString()));
    const bool insertedCol = page.insertLines(false, 0, 1);
    expect(insertedCol && d->colCount() == 5
               && d->cellAt(0, 1).text == QStringLiteral("标题")
               && d->cellAt(5, 2).formula.startsWith(QStringLiteral("=SUM(C1:C4)+#REF!*$B$1")),
           QStringLiteral("插入一列：格子右移，引用跟着改：")
               + (d->rowCount() > 5 && d->colCount() > 2 ? d->cellAt(5, 2).formula : QString()));
    page.undoStack()->undo();
    page.undoStack()->undo();
    expect(d->colCount() == 4 && d->rowCount() == 8, QStringLiteral("插入、删除行列能撤销"));

    const bool copiedAndPasted = page.copyCells(QRect(1, 6, 1, 1)) && page.pasteCells(6, 2);
    expect(copiedAndPasted
               && d->cellAt(6, 2).formula == QStringLiteral("=SUM(C1:C5)+D4*$A$1+LOG10(C4)")
               && d->cellAt(6, 2).cellId == 0,
           QStringLiteral("复制公式贴到右边一列：相对引用跟着挪、$ 的不动：")
               + (d->rowCount() > 6 && d->colCount() > 2 ? d->cellAt(6, 2).formula : QString()));
    QApplication::clipboard()->setText(QStringLiteral("甲\t12.5\n=A1\t乙"));
    expect(page.pasteCells(2, 1) && d->cellAt(2, 1).text == QStringLiteral("甲")
               && d->cellAt(2, 2).cellType == kCellTypeStaticNumber
               && d->cellAt(3, 1).formula == QStringLiteral("=A1"),
           QStringLiteral("别的程序的字按 Tab、换行分格，= 开头当公式，数当数"));
    expect(page.cutCells(QRect(1, 2, 1, 1)) && d->cellAt(2, 1).text.isEmpty()
               && page.pasteCells(7, 3) && d->cellAt(7, 3).text == QStringLiteral("甲"),
           QStringLiteral("剪切再粘贴"));
    page.setEditable(false);
    expect(!page.insertLines(true, 0, 1) && !page.pasteCells(0, 0),
           QStringLiteral("只读时不能插入、粘贴"));
}

/*
 * 运行态与编辑态分开（docs/ui/rpt-window.md 第 2 节）：运行态没有设计的按钮、格不能改；编辑态没有
 * 运行、打印、存档和清单；编辑态存了修改，运行态下一次运行前从库里重读；编辑态只读和外框接管保存、
 * 撤销、重做。在 runViewChecks 之后跑。
 */
void runIsolationChecks(arp::db::Database *db)
{
    using namespace arp::report;
    QString error;
    ReportPage viewer(ReportPage::Role::Viewer);
    viewer.setDatabase(db);
    QTableView *viewTable = viewer.findChild<QTableView *>(QStringLiteral("ReportTable"));
    expect(
        viewer.openReport(1, &error) && viewer.role() == ReportPage::Role::Viewer
            && viewTable->editTriggers() == QAbstractItemView::NoEditTriggers
            && !viewer.gridModel()->setData(viewer.gridModel()->index(0, 1), QStringLiteral("改"))
            && viewer.document()->cellAt(0, 1).text == QStringLiteral("遥测"),
        QStringLiteral("运行态改不了格"));
    const char *designOnly[] = {"report.save",     "report.saveAs",      "report.saveAsTemplate",
                                "report.formula",  "report.pickSignals", "report.timeAxis",
                                "report.settings", "report.design",      "ReportCellBar"};
    QStringList leaked;
    for (const char *name : designOnly) {
        if (viewer.findChild<QWidget *>(QLatin1String(name)) != nullptr) {
            leaked << QLatin1String(name);
        }
    }
    expect(leaked.isEmpty() && viewer.cellBar() == nullptr,
           QStringLiteral("运行态没有设计的按钮和格式条：") + leaked.join(QLatin1Char(' ')));

    ReportPage designer(ReportPage::Role::Designer);
    designer.setDatabase(db);
    const char *viewOnly[] = {"report.run", "report.print", "report.archive", "ReportSide",
                              "report.view"};
    QStringList extra;
    for (const char *name : viewOnly) {
        if (designer.findChild<QWidget *>(QLatin1String(name)) != nullptr) {
            extra << QLatin1String(name);
        }
    }
    expect(extra.isEmpty() && designer.cellBar() != nullptr && designer.reportList().isEmpty()
               && designer.findChild<QWidget *>(QStringLiteral("ReportDetail")) == nullptr
               && designer.findChild<QWidget *>(QStringLiteral("ReportStatusRow")) != nullptr,
           QStringLiteral("编辑态没有运行、打印、存档和清单，没有右侧属性栏，有格式条和状态条：")
               + extra.join(QLatin1Char(' ')));

    // 编辑态改了表头并保存；运行态不用重开，点运行前重读定义。
    expect(designer.openReport(1, &error)
               && designer.gridModel()->setData(designer.gridModel()->index(0, 1),
                                                QStringLiteral("有功"))
               && designer.saveReport(&error),
           QStringLiteral("编辑态改表头并保存：") + error);
    expect(viewer.document()->cellAt(0, 1).text == QStringLiteral("遥测"),
           QStringLiteral("运行态还是打开时的定义"));
    viewer.setRunDate(QDate(2026, 1, 10));
    viewer.findChild<QPushButton *>(QStringLiteral("report.run"))->click();
    expect(QTest::qWaitFor([&viewer]() { return !viewer.isRunning(); }, 30000)
               && viewer.document()->cellAt(0, 1).text == QStringLiteral("有功")
               && viewer.document()->cellAt(1, 1).runDisplay() == QStringLiteral("100.00"),
           QStringLiteral("运行前从库里重读定义，编辑态存的修改这一次运行就生效：")
               + viewer.document()->cellAt(0, 1).text);

    // 只读：组态工具里登录的不是维护角色。
    designer.setEditable(false);
    QTableView *designTable = designer.findChild<QTableView *>(QStringLiteral("ReportTable"));
    QPushButton *save = designer.findChild<QPushButton *>(QStringLiteral("report.save"));
    QLineEdit *formula = designer.findChild<QLineEdit *>(QStringLiteral("report.formula"));
    designTable->setCurrentIndex(designer.gridModel()->index(0, 1));
    expect(!designer.isEditable()
               && designTable->editTriggers() == QAbstractItemView::NoEditTriggers
               && !save->isEnabled() && !formula->isEnabled(),
           QStringLiteral("编辑态只读时格、保存、公式栏都不能用"));
    designer.setEditable(true);
    expect(designer.isEditable() && save->isEnabled() && formula->isEnabled(),
           QStringLiteral("放开以后又能改"));

    // 挂进组态工具：保存、撤销、重做交给外框，页里的按钮藏起来，快捷键不留（两处都有时都不触发）。
    designer.setFrameCommands(true);
    bool shortcutsGone = true;
    const QList<QAction *> actions = designer.actions();
    for (int i = 0; i < actions.size(); ++i) {
        shortcutsGone = shortcutsGone && actions.at(i)->shortcut().isEmpty();
    }
    QToolButton *undoButton = designer.findChild<QToolButton *>(QStringLiteral("report.undo"));
    expect(!actions.isEmpty() && shortcutsGone && !save->isVisibleTo(&designer)
               && !undoButton->isVisibleTo(&designer),
           QStringLiteral("外框接管时页里的保存、撤销、重做按钮和快捷键都不要"));
    designer.setFrameCommands(false);
    expect(save->isVisibleTo(&designer)
               && designer.actions().first()->shortcut() == QKeySequence::Save,
           QStringLiteral("单独用时保存按钮和 Ctrl+S 都在"));
}

/*
 * 模板（docs/ui/rpt-window.md 第 3 节）：打开内置日报模板，标题行加高、查询时段格写占位字；存成库里
 * 的模板；报表另存为模板；按模板新建报表、存好，运行态运行后标题是报表名、查询时段格写起止时间。
 */
void runTemplateChecks(arp::db::Database *db, const QString &snapDir)
{
    using namespace arp::report;
    QString error;
    ReportPage page(ReportPage::Role::Designer);
    page.resize(1400, 860);
    page.setDatabase(db);
    QSignalSpy saved(&page, SIGNAL(templateSaved(qint64)));
    expect(page.openTemplate(0, kReportTypeDaily, &error) && page.isTemplate()
               && page.templateId() == 0 && page.pageTitle() == QStringLiteral("日报（模板）"),
           QStringLiteral("打开内置日报模板：") + page.pageTitle() + error);
    QPushButton *pick = page.findChild<QPushButton *>(QStringLiteral("report.pickSignals"));
    QPushButton *asTemplate =
        page.findChild<QPushButton *>(QStringLiteral("report.saveAsTemplate"));
    expect(!pick->isEnabled() && !asTemplate->isEnabled(),
           QStringLiteral("模板不带信号关联，也不能再另存为模板"));
    QTableView *table = page.findChild<QTableView *>(QStringLiteral("ReportTable"));
    expect(table->rowHeight(0) > table->rowHeight(5)
               && shown(&page, 1, 0) == QStringLiteral("查询时段")
               && shown(&page, 2, 0) == QStringLiteral("时间")
               && page.document()->spanAt(2, 0).rowSpan == 3,
           QStringLiteral("内置版面：标题行加高、查询时段格写占位字、「时间」占三行表头"));
    // 重新做时间关联时时间列的居中留着。
    expect(page.fillTimeAxis(QRect(0, 5, 1, 24), 0, false) == 24
               && page.document()->cellAt(5, 0).hAlign == 2,
           QStringLiteral("时间关联不打掉时间列的居中"));
    if (!snapDir.isEmpty()) {
        expect(page.grab().save(QDir(snapDir).filePath(QStringLiteral("report-template.png"))),
               QStringLiteral("存截图：模板"));
    }
    page.document()->meta().REPORTNAME = QStringLiteral("主变日报模板");
    expect(page.saveReport(&error) && page.templateId() > 0 && saved.size() == 1
               && saved.last().at(0).toLongLong() == page.templateId(),
           QStringLiteral("内置模板存成库里的模板：") + error);
    const qint64 templateId = page.templateId();
    QList<ReportTemplateSummary> templates;
    expect(ReportTemplateStore(db).list(&templates, &error) && templates.size() == 1
               && templates.first().REPORTNAME == QStringLiteral("主变日报模板"),
           QStringLiteral("库里有这个模板：") + error);

    ReportDocument layout;
    expect(ReportTemplateStore(db).load(templateId, 0, &layout, &error),
           QStringLiteral("读模板：") + error);
    ReportDocument created =
        ReportTemplateStore::createReport(layout, QStringLiteral("1号主变日报"), 0);
    expect(ReportRepository(db).saveReport(&created, &error),
           QStringLiteral("按模板新建报表并存好：") + error);
    expect(page.openReport(created.meta().REPORTID, &error) && !page.isTemplate()
               && asTemplate->isEnabled(),
           QStringLiteral("打开按模板建的报表，能另存为模板"));
    qint64 copiedId = 0;
    expect(page.saveAsTemplate(QStringLiteral("复制的模板"), &copiedId, &error)
               && copiedId > templateId && !page.isTemplate()
               && page.document()->meta().REPORTID == created.meta().REPORTID,
           QStringLiteral("报表另存为模板，页面还是这张报表：") + error);

    ReportPage viewer(ReportPage::Role::Viewer);
    viewer.setDatabase(db);
    expect(viewer.openReport(created.meta().REPORTID, &error)
               && viewer.runReport(QDate(2026, 1, 10), &error),
           QStringLiteral("运行按模板建的报表：") + error);
    expect(shown(&viewer, 0, 0) == QStringLiteral("1号主变日报")
               && shown(&viewer, 1, 0).startsWith(QStringLiteral("2026-01-10 00:00"))
               && shown(&viewer, 5, 0) == QStringLiteral("00:00"),
           QStringLiteral("标题是报表名，查询时段格写起止时间，时间列有时刻：")
               + shown(&viewer, 1, 0));
    expect(ReportRepository(db).deleteReport(created.meta().REPORTID, &error)
               && ReportTemplateStore(db).remove(templateId, &error)
               && ReportTemplateStore(db).remove(copiedId, &error),
           QStringLiteral("清掉模板和这张报表：") + error);
}

/* 报表窗口：运行态的日期、存档；编辑态的公式栏、撤销、试算、多选；选信号窗。在前面的检查之后跑：
 * 库里有报表 1 和它的两份存档前的一份。 */
void runWindowChecks(arp::db::Database *db, const QString &snapDir)
{
    using namespace arp::report;
    QString error;
    ReportPage page(ReportPage::Role::Viewer);
    page.resize(1500, 900);
    page.setDatabase(db);
    expect(page.openReport(1, &error) && page.headingText() == QStringLiteral("新建日报")
               && page.runSummary().contains(QStringLiteral("点「运行」")),
           QStringLiteral("打开报表，标题是报表名，提示点运行：") + page.headingText());

    page.setRunDate(QDate(2026, 1, 10));
    page.stepPeriod(1);
    expect(page.runDate() == QDate(2026, 1, 11) && page.headingText() == QStringLiteral("新建日报"),
           QStringLiteral("往后翻一天，不自动运行"));
    page.stepPeriod(-1);
    // 工具栏「运行」（和 F5）在后台跑：先写「正在运行……」，回来以后标题带周期，下面写运行时间。
    QPushButton *run = page.findChild<QPushButton *>(QStringLiteral("report.run"));
    run->click();
    const bool running = page.isRunning() && page.runSummary().contains(QStringLiteral("正在运行"));
    expect(
        running && QTest::qWaitFor([&page]() { return !page.isRunning(); }, 30000)
            && page.headingText() == QStringLiteral("新建日报 2026-01-10")
            && page.runSummary().contains(QStringLiteral("运行于"))
            && page.document()->cellAt(1, 1).runDisplay() == QStringLiteral("100.00"),
        QStringLiteral("点运行后在后台跑，回来标题带周期，下面写运行时间：") + page.runSummary());
    // 查看同设计一样是整张网格：行号列号都在，后面空着的列也排着（同现场报表工具，只有打印不带）。
    QTableView *viewTable = page.findChild<QTableView *>(QStringLiteral("ReportTable"));
    expect(page.document()->usedRange().width() < page.document()->colCount()
               && !viewTable->isColumnHidden(page.document()->colCount() - 1)
               && viewTable->horizontalHeader()->isVisibleTo(&page)
               && viewTable->verticalHeader()->isVisibleTo(&page),
           QStringLiteral("查看时不是整张网格：空列藏了，或没有行号列号"));
    expect(page.runReport(page.runDate(), &error)
               && page.headingText() == QStringLiteral("新建日报 2026-01-10")
               && page.runSummary().contains(QStringLiteral("运行于")),
           QStringLiteral("宿主直接运行后标题带周期，下面写运行时间：") + page.runSummary());

    const int before = page.archives().size();
    qint64 archiveId = 0;
    expect(before == 1 && page.archiveRun(&archiveId, &error) && page.archives().size() == 2 &&
               page.archives().first().ID == archiveId,
           QStringLiteral("存档清单：原有一份，存档后两份、新的在前：%1").arg(before));
    QTableView *archiveTable = page.findChild<QTableView *>(QStringLiteral("report.archiveTable"));
    expect(
        page.openArchive(archiveId, &error) && page.showingArchive()
            && page.headingText().endsWith(QStringLiteral("（存档）")) && archiveTable != nullptr
            && archiveTable->isVisibleTo(&page)
            && archiveTable->model()->index(1, 1).data().toString() == QStringLiteral("100.00")
            && archiveTable->model()->index(1, 1).data(Qt::TextAlignmentRole).toInt()
                   == int(Qt::AlignRight | Qt::AlignVCenter)
            && archiveTable->model()->index(1, 0).data(Qt::TextAlignmentRole).toInt()
                   == int(Qt::AlignCenter)
            && archiveTable->model()->rowCount() >= page.document()->rowCount()
            && archiveTable->model()->columnCount() >= page.document()->colCount()
            && archiveTable->model()->headerData(1, Qt::Horizontal).toString()
                   == QStringLiteral("B")
            && archiveTable->horizontalHeader()->isVisibleTo(&page)
            && page.runSummary().contains(QStringLiteral("存的档")),
        QStringLiteral("打开存档按格摆回整张网格（行号列号、时段居中、数值靠右），下面写存档时间：")
            + page.headingText() + error);
    QListWidget *archiveList = page.findChild<QListWidget *>(QStringLiteral("report.archives"));
    expect(archiveList != nullptr && archiveList->currentRow() == 0,
           QStringLiteral("存档表里选中正在看的那份"));
    if (!snapDir.isEmpty()) {
        expect(page.grab().save(QDir(snapDir).filePath(QStringLiteral("report-archive.png"))),
               QStringLiteral("存截图：存档"));
    }
    // 旧系统写的存档里没有表格时原样显示 HTML。
    QTextBrowser *archiveView =
        page.findChild<QTextBrowser *>(QStringLiteral("report.archiveView"));
    QList<arp::DbParam> oldFile;
    oldFile << arp::DbParam::bytes(QStringLiteral("<p>旧存档</p>").toUtf8())
            << arp::DbParam::integerParam(archiveId);
    expect(db->execParams(QStringLiteral("UPDATE WEBREPORT SET WEBFILE = ? WHERE ID = ?"), oldFile,
                          &error)
               && page.openArchive(archiveId, &error) && archiveView->isVisibleTo(&page)
               && !archiveTable->isVisibleTo(&page)
               && archiveView->toPlainText().contains(QStringLiteral("旧存档")),
           QStringLiteral("没有表格的存档原样显示 HTML：") + error);
    expect(page.runReport(page.runDate(), &error) && !page.showingArchive() &&
               archiveList->selectedItems().isEmpty(),
           QStringLiteral("再运行回到报表，存档表不再选中"));
    if (!snapDir.isEmpty()) {
        expect(page.grab().save(QDir(snapDir).filePath(QStringLiteral("report-view.png"))),
               QStringLiteral("存截图：查看"));
    }
    QToolButton *sideToggle = page.findChild<QToolButton *>(QStringLiteral("report.sideToggle"));
    QWidget *side = page.findChild<QWidget *>(QStringLiteral("ReportSide"));
    sideToggle->click();
    const bool collapsed = !side->isVisibleTo(&page);
    sideToggle->click();
    expect(collapsed && side->isVisibleTo(&page), QStringLiteral("左栏可以收起再打开"));

    ReportPage design(ReportPage::Role::Designer);
    design.resize(1500, 900);
    design.setDatabase(db);
    expect(design.openReport(1, &error) && design.headingText() == QStringLiteral("新建日报"),
           QStringLiteral("编辑态打开报表：") + error);
    QTableView *table = design.findChild<QTableView *>(QStringLiteral("ReportTable"));
    QLineEdit *formula = design.findChild<QLineEdit *>(QStringLiteral("report.formula"));
    table->setCurrentIndex(design.gridModel()->index(0, 3));
    formula->setText(QStringLiteral("=1+1"));
    emit formula->returnPressed();
    const int steps = design.undoStack()->count();
    expect(design.document()->cellAt(0, 3).formula == QStringLiteral("=1+1") && steps >= 1
               && design.isModified(),
           QStringLiteral("公式栏写进单元格，记一条撤销"));
    design.undoStack()->undo();
    expect(design.document()->cellAt(0, 3).formula.isEmpty(), QStringLiteral("撤销公式"));
    design.undoStack()->redo();
    expect(design.document()->cellAt(0, 3).formula == QStringLiteral("=1+1"),
           QStringLiteral("重做公式"));

    table->setCurrentIndex(design.gridModel()->index(1, 1));
    expect(!formula->isEnabled() && formula->text().isEmpty()
               && formula->placeholderText().contains(QStringLiteral("信号关联")),
           QStringLiteral("信号格不在公式栏改，提示从哪里换：") + formula->placeholderText());
    const QString designBefore = design.gridModel()->index(1, 1).data().toString();
    design.setRunDate(QDate(2026, 1, 10));
    expect(design.trialRun(&error) && design.trialText(1, 1) == QStringLiteral("100.00")
               && design.undoStack()->count() == steps
               && design.gridModel()->index(1, 1).data().toString() == designBefore,
           QStringLiteral("试算的结果不改设计内容和撤销栈：") + design.trialText(1, 1));
    expect(design.runSummary().contains(QStringLiteral("试算 2026-01-10"))
               && design.cellToolTip(1, 1).contains(QStringLiteral("试算：100.00")),
           QStringLiteral("试算结论在底部状态条，各格试算值在悬停提示里：") + design.runSummary()
               + QStringLiteral(" / ") + design.cellToolTip(1, 1));
    if (!snapDir.isEmpty()) {
        table->selectionModel()->select(design.gridModel()->index(1, 1),
                                        QItemSelectionModel::Select);
        expect(design.grab().save(QDir(snapDir).filePath(QStringLiteral("report-design.png"))),
               QStringLiteral("存截图：设计"));
    }

    // 多选：属性栏只留取值和小数位，小数位一次改到选中的每个信号格，记一条撤销。
    QComboBox *cellType = design.findChild<QComboBox *>(QStringLiteral("report.cellType"));
    QSpinBox *decimals = design.findChild<QSpinBox *>(QStringLiteral("report.decimals"));
    table->setCurrentIndex(design.gridModel()->index(1, 1));
    table->selectionModel()->select(
        QItemSelection(design.gridModel()->index(1, 1), design.gridModel()->index(2, 2)),
        QItemSelectionModel::ClearAndSelect);
    const int batchBefore = design.undoStack()->count();
    decimals->setValue(4);
    bool allFour = true;
    for (int r = 1; r <= 2; ++r) {
        for (int c = 1; c <= 2; ++c) {
            allFour = allFour && design.document()->cellAt(r, c).decimalPlaces == 4;
        }
    }
    expect(cellType != nullptr && !cellType->isVisibleTo(&design) && allFour
               && design.undoStack()->count() == batchBefore + 1,
           QStringLiteral("多选时一起改小数位"));
    design.undoStack()->undo();
    expect(design.document()->cellAt(2, 2).decimalPlaces != 4,
           QStringLiteral("撤销一起改的小数位"));
    expect(table->columnWidth(1) > table->columnWidth(6),
           QStringLiteral("列宽按内容量：信号列比空列宽"));
    // 查询时段格：当前格设成它，网格写占位字；再点一次取消。
    expect(design.toggleQueryRangeCell(0, 5) && design.document()->showQueryRange()
               && shown(&design, 0, 5) == QStringLiteral("查询时段")
               && design.toggleQueryRangeCell(0, 5) && !design.document()->showQueryRange(),
           QStringLiteral("设查询时段格再取消"));

    QList<HTDAYSTORE> registrations;
    design.registrations(&registrations, &error);
    SignalPickerDialog picker(registrations);
    expect(picker.visiblePoints() == 1, QStringLiteral("选信号窗缺省只列分钟级遥测"));
    picker.setFilterText(QStringLiteral("没有这个"));
    expect(picker.visiblePoints() == 0, QStringLiteral("搜索不到时树里没有点"));
    picker.setFilterText(QString());
    picker.selectSignal(1);
    expect(picker.hasSignal() && picker.signal().ID == 1 && picker.decimals() == 2,
           QStringLiteral("点一个信号就是选了它，缺省小数位 2（同数据面板）"));

    // 同原报表工具的信号关联：从选的信号起按设备的信号表往后取（同遥测、同存储周期），不够时
    // 取到末尾、给出一共有几个。
    QList<HTDAYSTORE> device;
    for (int i = 0; i < 4; ++i) {
        HTDAYSTORE point;
        point.ID = 11 + i;
        point.SIGTYPE = i == 2 ? arp::report::kSigTypePower : arp::report::kSigTypeAnalog;
        point.STOREMODE = 1;
        point.SIGNAME = QStringLiteral("量%1").arg(i + 1);
        point.SITENAME = QStringLiteral("测试站");
        point.BAYNAME = QStringLiteral("测试间隔");
        point.EQUIPNAME = QStringLiteral("测试设备");
        device.append(point);
    }
    SignalPickerDialog sequence(device);
    sequence.selectSignal(12);
    int available = 0;
    const QList<HTDAYSTORE> two = sequence.signalsFrom(2, &available);
    expect(two.size() == 2 && two.at(0).ID == 12 && two.at(1).ID == 14 && available == 2,
           QStringLiteral("从选的信号起按设备的信号表往后取，跳过别的类型"));
    expect(sequence.signalsFrom(3, &available).size() == 2 && available == 2,
           QStringLiteral("信号不够时只取到末尾，给出一共有几个"));
    if (!snapDir.isEmpty()) {
        picker.resize(picker.sizeHint().expandedTo(QSize(900, 520)));
        expect(picker.grab().save(QDir(snapDir).filePath(QStringLiteral("report-picker.png"))),
               QStringLiteral("存截图：选信号"));
    }
}

/* 单位夹具：遥测 11 的 RTANALOG.SIGUNITNAMEID 指向 STDVALUNIT 的 kW（其余非空列都填 0）。 */
bool insertAnalogUnit(arp::db::Database *db, QString *error)
{
    const QStringList columns = QStringList()
        << "SITEID" << "BAYID" << "PROPERTY" << "SIGNALGRADE" << "TYPE" << "NODEALIAID" << "UNITID"
        << "UNITMODELID" << "POINTID" << "ALARMAVAILBLE" << "ALARMTOP" << "ALARMTOPDEATH"
        << "ALARMBOTTOM" << "ALARMBOTTOMDEATH" << "ALARMGRADE" << "ALARMHITOP" << "ALARMHITOPDEATH"
        << "ALARMLOWBOTTOM" << "ALARMLOWBOTTOMDEATH" << "ALARMCHANGEVALUE" << "PTORCT" << "TIMESPARA"
        << "ADDPARA" << "SENSITY" << "CALCID" << "STOREMODE" << "LINKCTRLID" << "SCALE" << "SCOPE"
        << "YCMAXVALUE" << "UNITLOGICID" << "FUN" << "INF" << "CPUADR" << "LINKYSID";
    QStringList zeros;
    for (int i = 0; i < columns.size(); ++i) {
        zeros << QStringLiteral("0");
    }
    return db->exec(QStringLiteral("INSERT INTO STDVALUNIT (VALUNITID, VALUNITNAME) VALUES (7, 'kW')"),
                    error)
           && db->exec(QStringLiteral("INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SIGUNITNAMEID, %1) "
                                      "VALUES (11, '测试遥测', 7, %2)")
                           .arg(columns.join(QStringLiteral(", ")), zeros.join(QStringLiteral(", "))),
                       error);
}

/*
 * 列拖放（用户 2026-11-30「报表组态改为列拖动关联时间与信号点」）：数据面板的筛选与选择、拖放内容的
 * 编解码；单个信号拖到列头铺满时间轴的行并写表头和单位、一条撤销；设备拖入一次铺两列、超出时加列；
 * 时间项按周期填整列、周期不对拒；模板拒信号、只读全拒；没有时间轴时按周期从数据首行起；列头右键
 * 的整列统计类型、小数位、清除关联；网格上真的发拖放事件时高亮落点整列。
 */
void runDropChecks(arp::db::Database *db, const QString &snapDir)
{
    using namespace arp::report;
    QString error;
    expect(insertAnalogUnit(db, &error), QStringLiteral("单位夹具：") + error);

    ReportSourcePanel panel;
    expect(panel.loadRegistrations(db, &error) && panel.visiblePoints() == 2,
           QStringLiteral("数据面板读出 2 个登记：") + error);
    panel.setKindFilter(kSigTypePower);
    const int powerOnly = panel.visiblePoints();
    panel.setKindFilter(0);
    panel.setFilterText(QStringLiteral("遥测"));
    const int searched = panel.visiblePoints();
    panel.setFilterText(QString());
    expect(powerOnly == 1 && searched == 1 && panel.visiblePoints() == 2,
           QStringLiteral("数据面板按遥脉筛、按名称搜"));

    ReportPage design(ReportPage::Role::Designer);
    design.setDatabase(db);
    design.setAttribute(Qt::WA_DontShowOnScreen, true);
    design.resize(1400, 820);
    design.newReport(ReportTemplateStore::builtInLayout(kReportTypeDaily, QStringLiteral("拖放日报")));
    design.show();
    QApplication::processEvents();
    int axisCol = -1;
    int first = 0;
    int count = 0;
    int offset = 0;
    bool quarter = false;
    expect(design.timeAxis(&axisCol, &first, &count, &offset, &quarter) && axisCol == 0
               && first == 5 && count == 24 && offset == 0 && !quarter,
           QStringLiteral("认出模板的时间轴：A6～A29"));

    expect(panel.selectSignals(QList<qint64>() << 1), QStringLiteral("选中测试遥测"));
    std::unique_ptr<QMimeData> mime(encodeDropPayload(panel.selectionPayload()));
    ReportDropPayload one;
    expect(decodeDropPayload(mime.get(), &one) && !one.isTime && one.signalList.size() == 1
               && one.signalList.first().ID == 1 && one.valueChoice == -1 && one.decimals == 2,
           QStringLiteral("拖放内容编码再解码不变"));
    const ReportDocument *doc = design.document();
    const int before = design.undoStack()->count();
    QString message;
    bool bound = design.dropPayload(one, 1, -1, &message);
    for (int r = 5; r < 29 && bound; ++r) {
        const arp::report::ReportCell &cell = doc->cellAt(r, 1);
        bound = cell.cellType == kCellTypeSignal && cell.linkId == 1
                && cell.statType == kStatDayAnalogHour && cell.offsetTime == r - 5
                && cell.decimalPlaces == 2;
    }
    expect(bound && doc->cellAt(3, 1).text == QStringLiteral("测试遥测")
               && doc->cellAt(4, 1).text == QStringLiteral("kW")
               && design.undoStack()->count() == before + 1,
           QStringLiteral("单个信号拖到 B 列头：B6～B29 整点值，第 4 行名称、第 5 行单位，一条撤销：")
               + message);
    design.undoStack()->undo();
    expect(doc->cellAt(5, 1).cellType != kCellTypeSignal && doc->cellAt(3, 1).text == QStringLiteral("Ia"),
           QStringLiteral("撤销一次就把整列关联、表头、单位一起撤掉"));
    design.undoStack()->redo();

    expect(panel.selectEquipment(QStringLiteral("测试设备")), QStringLiteral("选中设备"));
    const ReportDropPayload equip = panel.selectionPayload();
    expect(equip.signalList.size() == 2 && design.dropPayload(equip, 4, 10, &message)
               && doc->cellAt(5, 4).linkId == 1 && doc->cellAt(5, 5).linkId == 2
               && doc->cellAt(5, 5).statType == kStatDayPowerHourEnergy
               && doc->cellAt(28, 5).offsetTime == 23
               && doc->cellAt(3, 5).text == QStringLiteral("测试遥脉"),
           QStringLiteral("拖设备到 E 列的格上：两个信号铺 E、F 两列，遥脉取整点时段电度量：")
               + message);
    const int cols = doc->colCount();
    expect(design.dropPayload(equip, cols - 1, -1, &message) && doc->colCount() == cols + 1
               && doc->cellAt(5, cols).linkId == 2,
           QStringLiteral("拖到最后一列时不够的列自动加上"));
    expect(design.dropPayload(one, 0, -1, &message) && doc->cellAt(5, 0).cellType == kCellTypeTimeLabel
               && doc->cellAt(5, 1).linkId == 1,
           QStringLiteral("信号落在时间列上时从右边一列起，不盖时间轴"));

    ReportDropPayload month;
    month.isTime = true;
    month.timeKind = SourceTimeDay;
    expect(!design.dropPayload(month, 2, -1, &message) && message.contains(QStringLiteral("日报")),
           QStringLiteral("日报里拖月报的时间项被拒：") + message);
    ReportDropPayload quarterTime;
    quarterTime.isTime = true;
    quarterTime.timeKind = SourceTimeQuarter;
    expect(design.dropPayload(quarterTime, 2, -1, &message) && doc->rowCount() >= 5 + 96
               && doc->cellAt(5, 2).offsetTime == kTimeOffset15MinBase
               && doc->cellAt(100, 2).offsetTime == kTimeOffset15MinBase + 95,
           QStringLiteral("拖 15 分钟时间项填 96 格：") + message);
    ReportDropPayload query;
    query.isTime = true;
    query.timeKind = SourceTimeQueryRange;
    expect(design.dropPayload(query, 6, 1, &message) && doc->showQueryRange(),
           QStringLiteral("拖查询时段设查询时段格：") + message);

    // 列头右键的整列操作。
    const int stats = design.setColumnStatType(1, kStatDayAnalogMax);
    const int places = design.setColumnDecimals(1, 3);
    expect(stats == 24 && doc->cellAt(10, 1).statType == kStatDayAnalogMax && places == 24
               && doc->cellAt(10, 1).decimalPlaces == 3
               && design.setColumnStatType(5, kStatDayAnalogMax) == 0,
           QStringLiteral("整列改统计类型、小数位；遥脉列不接遥测的统计码"));
    const int steps = design.undoStack()->count();
    expect(design.clearColumnBindings(1) == 24 && doc->cellAt(10, 1).cellType == kCellTypeText
               && doc->cellAt(3, 1).text == QStringLiteral("测试遥测")
               && design.undoStack()->count() == steps + 1,
           QStringLiteral("清除整列关联，文字表头留着，一条撤销"));
    design.undoStack()->undo();

    // 只读全拒，模板拒信号、接时间项。
    design.setEditable(false);
    expect(!design.dropPayload(one, 7, -1, &message) && message.contains(QStringLiteral("只读")),
           QStringLiteral("只读时不接拖放：") + message);
    design.setEditable(true);
    ReportPage tpl(ReportPage::Role::Designer);
    tpl.setDatabase(db);
    expect(tpl.openTemplate(0, kReportTypeDaily, &error), QStringLiteral("打开内置日报模板：") + error);
    ReportDropPayload hour;
    hour.isTime = true;
    hour.timeKind = SourceTimeHour;
    expect(!tpl.dropPayload(one, 2, -1, &message) && message.contains(QStringLiteral("模板"))
               && tpl.dropPayload(hour, 3, -1, &message)
               && tpl.document()->cellAt(5, 3).cellType == kCellTypeTimeLabel,
           QStringLiteral("模板拒信号、接时间项：") + message);

    // 没有时间轴的月报：信号按周期 31 行从数据首行起，只有一行表头时写「名（单位）」。
    ReportDocument blank =
        ReportDocument::startingLayout(kReportTypeMonthly, QStringLiteral("空月报"));
    for (int r = 0; r < blank.rowCount(); ++r) {
        blank.cellAt(r, 0).clearKeepingStyle();
    }
    ReportPage monthly(ReportPage::Role::Designer);
    monthly.setDatabase(db);
    monthly.newReport(blank);
    expect(monthly.dropPayload(one, 2, 3, &message)
               && monthly.document()->cellAt(1, 2).statType == kStatMonthAnalogDayAvg
               && monthly.document()->cellAt(31, 2).cellType == kCellTypeSignal
               && monthly.document()->cellAt(0, 2).text == QStringLiteral("测试遥测（kW）"),
           QStringLiteral("没有时间轴的月报：第 2～32 行日平均，表头写名称和单位：") + message);
    expect(monthly.dropPayload(month, 0, -1, &message)
               && monthly.document()->cellAt(1, 0).cellType == kCellTypeTimeLabel
               && monthly.document()->cellAt(0, 0).text == QStringLiteral("时间"),
           QStringLiteral("月报拖入 1～31 日，空表头写「时间」：") + message);

    // 网格上真的发拖放事件：经过列头高亮整列，放下关联。
    QTableView *table = design.findChild<QTableView *>(QStringLiteral("ReportTable"));
    QWidget *headerPort = table->horizontalHeader()->viewport();
    const int x = table->horizontalHeader()->sectionViewportPosition(7) + 4;
    QMimeData *dragged = encodeDropPayload(one);
    QDragEnterEvent enter(QPoint(x, 4), Qt::CopyAction, dragged, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(headerPort, &enter);
    QWidget *highlight = design.findChild<QWidget *>(QStringLiteral("report.dropHighlight"));
    const bool lit = highlight != nullptr && highlight->isVisible()
                     && highlight->geometry().left()
                            == table->horizontalHeader()->sectionViewportPosition(7);
    if (!snapDir.isEmpty()) {
        QSplitter window;
        window.setAttribute(Qt::WA_DontShowOnScreen, true);
        ReportSourcePanel *side = new ReportSourcePanel(&window);
        side->loadRegistrations(db, &error);
        side->selectEquipment(QStringLiteral("测试设备"));
        window.addWidget(side);
        design.setParent(&window);
        window.addWidget(&design);
        window.resize(1600, 900);
        window.setSizes(QList<int>() << 300 << 1300);
        window.show();
        QApplication::processEvents();
        QApplication::sendEvent(headerPort, &enter);
        QApplication::processEvents();
        expect(window.grab().save(QDir(snapDir).filePath(QStringLiteral("report-drop.png"))),
               QStringLiteral("存截图：拖放"));
        design.setParent(nullptr);
    }
    QDropEvent drop(QPoint(x, 4), Qt::CopyAction, dragged, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(headerPort, &drop);
    expect(lit && drop.isAccepted() && doc->cellAt(5, 7).linkId == 1 && !highlight->isVisible(),
           QStringLiteral("拖过列头高亮 H 列，放下关联 H 列：") + design.runSummary());
    delete dragged;
}

} // namespace

int main(int argc, char **argv)
{
    /* 先解析选项再建 QApplication：--help、--version 在没有显示的机器上也能用。 */
    arp::core::Cli cli(kProgram,
                       "用法：arp_report_page_check [--check | --design] <arp_db_sqlite 驱动> "
                       "<01_schema.sql>\n"
                       "--check 时自动核对后退出；不给时打开报表页窗口供手工查看。");
    cli.addOption("check", false, "自动核对报表页的数据流后退出");
    cli.addOption("design", false, "手工查看时打开编辑态；不给时是运行态");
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
        const ReportPage::Role role =
            cli.has("design") ? ReportPage::Role::Designer : ReportPage::Role::Viewer;
        window.setCentralWidget(arp::report::createReportPage(role, &window, &db));
        window.resize(1200, 760);
        window.show();
        return app.exec();
    }
    {
        ReportPage page(ReportPage::Role::Designer);
        page.setDatabase(&db);
        page.resize(1200, 760);
        runDesignChecks(&page, &db);
    }
    runViewChecks(&db);
    runSheetChecks();
    runIsolationChecks(&db);
    const QString snapDir = QString::fromStdString(cli.value("snap"));
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
    }
    runTemplateChecks(&db, snapDir);
    runWindowChecks(&db, snapDir);
    runDropChecks(&db, snapDir);
    db.close();
    if (g_failures > 0) {
        errorStream() << kProgram << ": " << g_failures << QStringLiteral(" 项失败，共 ") << g_checks << QStringLiteral(" 项\n");
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
