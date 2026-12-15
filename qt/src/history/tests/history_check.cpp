/*
 * arp_history_check：历史数据查询窗口的自检（docs/ui/history-query.md 第 7 节）。
 *   arp_history_check --check <arp_db_sqlite> <01_schema.sql> <history_fixture.sql>
 *     临时 SQLite 库装建库脚本和合成夹具，经 hisstore 的关系库后端写已知曲线，核对：
 *     采样值——选点树（类型、搜索、最多几个点）、原始粒度的并集与沿用值、小时和日的分段取值、
 *     遥脉增量（回零那段不计）、统计与越限次数和时长（跨区间开头、未恢复、突变不计）、区间上限、导出；
 *     事件——14 类各自的条数和内容、厂站间隔设备、级别、确认、关键字、多类按时间归并、正序倒序、
 *     分页边界（第 500、501 条）、详情、双击定位、导出；从告警窗、曲线打开时切到对应页。
 *   arp_history_check --layout-check <宽x高>：不接库，版面检查。
 *   arp_history_check --snap <目录> <arp_db_sqlite> <01_schema.sql> <history_fixture.sql>：两页截图。
 * 临时库在 QTemporaryDir 里，每次运行唯一。
 */

#include "arp/db/database.h"
#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/hisstore/store_units.h"
#include "arp/history/event_page.h"
#include "arp/history/event_query.h"
#include "arp/history/history_window.h"
#include "arp/history/point_tree.h"
#include "arp/history/sample_page.h"
#include "arp/history/table_output.h"
#include "arp/scada/quality.h"
#include "arp/ui/layout_audit.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"

#include <QAbstractItemModel>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTest>
#include <QStringList>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextStream>

#include <cstdio>

namespace {

using arp::DbParam;
using arp::hisstore::HistoryPoint;
using arp::hisstore::Segment;
using arp::history::EventCategory;
using arp::history::EventLevel;
using arp::history::Granularity;

const char kProgram[] = "arp_history_check";

void printLine(FILE *stream, const QString &text) {
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << text << QLatin1Char('\n');
}

void printError(const QString &text) {
    printLine(stderr, QString::fromLatin1(kProgram) + QStringLiteral(": ") + text);
}

class Checks {
public:
    void expect(bool ok, const QString &what) {
        ++m_count;
        if (!ok) {
            m_problems << what;
        }
    }
    void add(const QStringList &problems) { m_problems += problems; }
    const QStringList &problems() const { return m_problems; }
    int count() const { return m_count; }

private:
    QStringList m_problems;
    int m_count = 0;
};

QDateTime at(int day, int hour, int minute = 0, int second = 0) {
    return QDateTime(QDate(2026, 1, day), QTime(hour, minute, second));
}

qint64 msAt(int day, int hour, int minute = 0, int second = 0) {
    return at(day, hour, minute, second).toMSecsSinceEpoch();
}

/* 已知曲线：测试电压（登记 1，分钟级，一小时一个点）10 日 h 时为 100+h，5 时无效；
 * 测试电流（登记 2，秒级）10 日 8 时 1、8:00:30 变 3，9 时段承接 3；
 * 测试电量（登记 3）表底 12 时前 5000+10h，12 时换表回零后 10(h-12)。 */
bool writeCurves(arp::db::Database *db, QString *error) {
    arp::hisstore::RelationalBackend backend(db);
    Segment voltage;
    voltage.linkId = 1;
    voltage.storeMode = arp::hisstore::kStoreMinute;
    voltage.startMs = msAt(10, 0);
    voltage.periodMs = 3600000;
    Segment energy = voltage;
    energy.linkId = 3;
    energy.energy = true;
    for (int hour = 0; hour < 24; ++hour) {
        if (hour == 5) {
            voltage.points << HistoryPoint(msAt(10, hour),
                                           arp::hisstore::CurveCodec::missingValue(),
                                           arp::scada::quality::Invalid);
        } else {
            voltage.points << HistoryPoint(msAt(10, hour), 100.0 + hour, 0);
        }
        energy.points << HistoryPoint(msAt(10, hour),
                                      hour < 12 ? 5000.0 + 10 * hour : 10.0 * (hour - 12), 0);
    }
    Segment hour8;
    hour8.linkId = 2;
    hour8.storeMode = arp::hisstore::kStoreSecond;
    hour8.startMs = msAt(10, 8);
    hour8.points << HistoryPoint(msAt(10, 8), 1.0, 0) << HistoryPoint(msAt(10, 8, 0, 30), 3.0, 0);
    Segment hour9 = hour8;
    hour9.startMs = msAt(10, 9);
    hour9.points.clear();
    hour9.points << HistoryPoint(msAt(10, 9), 3.0, 0);
    return backend.writeSegment(voltage, error) && backend.writeSegment(energy, error) &&
           backend.writeSegment(hour8, error) && backend.writeSegment(hour9, error);
}

/* 分页用：12 日 0 时起每秒一条遥信变位，共 520 条。 */
bool writeBulkCos(arp::db::Database *db, QString *error) {
    const bool transaction = db->supportsTransactions() && db->beginTransaction(error);
    for (int i = 0; i < 520; ++i) {
        const QList<DbParam> params =
            QList<DbParam>()
            << DbParam::integerParam(1000 + i)
            << DbParam::text(
                   at(12, 0, 0, 0).addSecs(i).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        if (!db->execParams(
                QStringLiteral("INSERT INTO HTCOSLOG (LOCALID, REMOTEID, SITENAME, YXID, YXNAME, "
                               "OLDVALUE, NEWVALUE, STARTTIME, MSEC, SITEID, FLAGACK) VALUES "
                               "(?, 0, '测试站', 101, '测试开关一位置', 0, 1, ?, 0, 1, 0)"),
                params, error)) {
            return false;
        }
    }
    return !transaction || db->commitTransaction(error);
}

bool buildDatabase(const QStringList &args, const QString &dir, arp::db::Database *db,
                   QString *error) {
    const QString ini = dir + QStringLiteral("/history.ini");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(args.at(0), dir + QStringLiteral("/history.sqlite"))
                   .toUtf8());
    file.close();
    int statements = 0;
    return db->loadFromIni(ini, error) && db->open(error) &&
           db->execScript(args.at(1), &statements, error) &&
           db->execScript(args.at(2), &statements, error) && writeCurves(db, error) &&
           writeBulkCos(db, error);
}

QString cell(QAbstractItemModel *model, int row, int column) {
    return model->index(row, column).data().toString();
}

void checkPointTree(arp::history::SamplePage *page, Checks *checks) {
    arp::history::PointTree *tree = page->pointTree();
    checks->expect(tree->visiblePoints() == 3, QStringLiteral("选点树不是 3 个点"));
    tree->setTypeFilter(3);
    checks->expect(tree->visiblePoints() == 1, QStringLiteral("只看遥脉时不是 1 个点"));
    tree->setTypeFilter(0);
    tree->setFilterText(QStringLiteral("电流"));
    checks->expect(tree->visiblePoints() == 1, QStringLiteral("搜索「电流」不是 1 个点"));
    tree->setFilterText(QString());
    tree->setMaxChecked(2);
    const bool two = tree->setChecked(1, true) && tree->setChecked(2, true);
    const bool third = tree->setChecked(3, true);
    checks->expect(two && !third && tree->checkedIds() == (QList<qint64>() << 1 << 2) &&
                       tree->hintText().contains(QStringLiteral("最多")),
                   QStringLiteral("超过上限的点也勾上了，或没有提示"));
    tree->setMaxChecked(8);
    tree->setChecked(1, false);
    tree->setChecked(2, false);
}

void checkSamples(arp::history::SamplePage *page, Checks *checks) {
    QAbstractItemModel *model = page->tableModel();
    arp::history::PointTree *tree = page->pointTree();
    QString error;
    tree->setChecked(1, true);
    tree->setChecked(2, true);
    page->setRange(at(10, 8), at(10, 10));
    page->setGranularity(Granularity::Raw);
    checks->expect(page->runQuery(&error) && model->rowCount() == 3 && model->columnCount() == 5,
                   QStringLiteral("原始粒度不是 3 行 5 列：") + error);
    checks->expect(cell(model, 1, 0) == QStringLiteral("2026-01-10 08:00:30") &&
                       cell(model, 1, 1) == QStringLiteral("108.00") &&
                       model->index(1, 1).data(Qt::ForegroundRole).isValid() &&
                       !model->index(1, 3).data(Qt::ForegroundRole).isValid() &&
                       cell(model, 1, 3) == QStringLiteral("3.00"),
                   QStringLiteral("原始粒度的并集或沿用值不对：") + cell(model, 1, 1));

    tree->setChecked(2, false);
    tree->setChecked(3, true);
    page->setRange(at(10, 0), at(11, 0));
    page->setGranularity(Granularity::Hour);
    page->setBucketValue(arp::history::BucketValue::Average);
    checks->expect(page->runQuery(&error) && model->rowCount() == 24 &&
                       cell(model, 3, 1) == QStringLiteral("103.00") &&
                       cell(model, 5, 2) == QStringLiteral("缺数"),
                   QStringLiteral("小时粒度的取值或缺数不对：") + error);
    page->setBucketValue(arp::history::BucketValue::Sum);
    checks->expect(page->runQuery(&error) && cell(model, 1, 3) == QStringLiteral("10.00") &&
                       cell(model, 11, 3) == QStringLiteral("0.00") &&
                       cell(model, 12, 3) == QStringLiteral("10.00"),
                   QStringLiteral("遥脉每小时增量不对（回零那段应为 0）"));
    page->setGranularity(Granularity::Day);
    page->setBucketValue(arp::history::BucketValue::Average);
    checks->expect(page->runQuery(&error) && model->rowCount() == 1 &&
                       cell(model, 0, 1) == QStringLiteral("111.78") &&
                       cell(model, 0, 2) == QStringLiteral("部分缺数"),
                   QStringLiteral("日粒度的平均或品质不对：") + cell(model, 0, 1));

    const QList<arp::history::PointStats> stats = page->stats();
    const bool twoPoints = stats.size() == 2;
    checks->expect(twoPoints && stats.at(0).maximum == 123.0 &&
                       stats.at(0).maximumMs == msAt(10, 23) && stats.at(0).minimum == 100.0 &&
                       qAbs(stats.at(0).validRatio - 23.0 / 24.0) < 1e-9,
                   QStringLiteral("统计的最大、最小或有效占比不对"));
    checks->expect(twoPoints && stats.at(0).hasLimits && stats.at(0).limits.upperCount == 2 &&
                       stats.at(0).limits.upperMs == 45 * 60000 &&
                       stats.at(0).limits.lowerCount == 1 &&
                       stats.at(0).limits.lowerMs == 4 * 3600000,
                   QStringLiteral("越限次数或时长不对（跨区间开头的计交集，没恢复的计到区间末）"));
    checks->expect(
        twoPoints && !stats.at(1).hasLimits && stats.at(1).sum == 220.0 && stats.at(1).resets == 1,
        QStringLiteral("遥脉的增量或回零次数不对"));

    QTemporaryDir dir;
    const QString csv = dir.filePath(QStringLiteral("samples.csv"));
    checks->expect(page->exportCsv(csv, &error), QStringLiteral("导出采样值失败：") + error);
    QFile file(csv);
    file.open(QIODevice::ReadOnly);
    const QByteArray bytes = file.readAll();
    checks->expect(bytes.startsWith("\xEF\xBB\xBF") && bytes.count("\r\n") == 1 + 1 + 1 + 1 + 2,
                   QStringLiteral("导出的 CSV 不是表头、1 行、空行、统计表头和 2 行统计"));
    checks->expect(
        arp::history::tableHtml(page->outputTable()).contains(QStringLiteral("历史数据")),
        QStringLiteral("打印的内容没有标题"));

    tree->setChecked(1, false);
    tree->setChecked(3, false);
    tree->setChecked(2, true);
    page->setRange(at(1, 0), at(9, 0));
    page->setGranularity(Granularity::Raw);
    checks->expect(!page->runQuery(&error) && error.contains(QStringLiteral("7 天")),
                   QStringLiteral("秒级的点按原始粒度查 8 天没有提示：") + error);
    page->setGranularity(Granularity::Day);
    checks->expect(page->runQuery(&error) && model->rowCount() == 8,
                   QStringLiteral("秒级的点按日查 8 天（后台逐段算）没有查出 8 行：") + error);
    page->setRange(at(1, 0), at(1, 0).addDays(32));
    checks->expect(!page->runQuery(&error) && error.contains(QStringLiteral("31 天")),
                   QStringLiteral("秒级的点按日查 32 天没有提示：") + error);
    tree->setChecked(2, false);
    tree->setChecked(1, true);
    page->setRange(at(1, 0), at(1, 0).addDays(1000));
    checks->expect(page->runQuery(&error) && model->rowCount() == 1000,
                   QStringLiteral("分钟级的点按日查 1000 天没有查出 1000 行：") + error);
    page->setRange(at(1, 0), at(1, 0).addDays(1100));
    checks->expect(!page->runQuery(&error) && error.contains(QStringLiteral("1096 天")),
                   QStringLiteral("分钟级的点按日查 1100 天没有提示：") + error);
    tree->setChecked(1, false);
}

QList<EventCategory> only(EventCategory category) { return QList<EventCategory>() << category; }

void checkEvents(arp::history::EventPage *page, Checks *checks) {
    QString error;
    const int expected[arp::history::kEventCategoryCount] = {3, 1, 4, 1, 1, 1, 1,
                                                             1, 1, 1, 1, 1, 1, 1};
    page->setRange(at(10, 0), at(11, 0));
    const QList<EventCategory> all = arp::history::allEventCategories();
    QStringList wrong;
    for (int i = 0; i < all.size(); ++i) {
        page->setCategories(only(all.at(i)));
        if (!page->runQuery(&error) || page->total() != expected[i]) {
            wrong << arp::history::eventCategoryTitle(all.at(i)) +
                         QStringLiteral(" %1 条 %2").arg(page->total()).arg(error);
        }
    }
    checks->expect(wrong.isEmpty(),
                   QStringLiteral("各类的条数不对：") + wrong.join(QStringLiteral("；")));

    QAbstractItemModel *model = page->tableModel();
    page->setCategories(only(EventCategory::Cos));
    page->runQuery(&error);
    checks->expect(cell(model, 0, 0) == QStringLiteral("2026-01-10 09:30:00:000") &&
                       cell(model, 0, 4) == QStringLiteral("测试开关一位置 1 → 0") &&
                       cell(model, 0, 5) == QStringLiteral("未确认") &&
                       cell(model, 2, 5) == QStringLiteral("✓ 测试值班员"),
                   QStringLiteral("遥信变位的时间、内容或确认不对：") + cell(model, 0, 4));
    page->setCategories(only(EventCategory::Limit));
    page->runQuery(&error);
    checks->expect(page->rows().size() == 4 &&
                       page->rows().last().content.contains(QStringLiteral("越上上限")),
                   QStringLiteral("越限的内容没写越限类型"));
    page->setCategories(only(EventCategory::Ticket));
    page->runQuery(&error);
    checks->expect(cell(model, 0, 2) == QStringLiteral("测试站") &&
                       cell(model, 0, 3) == QStringLiteral("测试间隔一"),
                   QStringLiteral("五防操作票的厂站、间隔没有按编号写出名称"));
    page->setCategories(only(EventCategory::ConfigChange));
    page->runQuery(&error);
    checks->expect(cell(model, 0, 4).contains(QStringLiteral("测试改参数")),
                   QStringLiteral("组态修改没有连上索引表的内容"));

    page->setCategories(QList<EventCategory>()
                        << EventCategory::Cos << EventCategory::Soe << EventCategory::Operation);
    page->runQuery(&error);
    QList<EventCategory> order;
    for (int i = 0; i < page->rows().size(); ++i) {
        order << page->rows().at(i).category;
    }
    checks->expect(order == (QList<EventCategory>()
                             << EventCategory::Cos << EventCategory::Operation << EventCategory::Cos
                             << EventCategory::Soe << EventCategory::Cos),
                   QStringLiteral("多类没有按时间（到毫秒）倒序归并"));
    page->setAscending(true);
    checks->expect(
        page->rows().size() == 5 && cell(model, 0, 0) == QStringLiteral("2026-01-10 08:00:00:120"),
        QStringLiteral("正序时第一条不是最早的"));
    page->setAscending(false);

    page->setCategories(only(EventCategory::Operation));
    page->runQuery(&error);
    page->selectRow(0);
    checks->expect(page->detailText().contains(QStringLiteral("操作人\t测试操作员")) &&
                       page->detailText().contains(QStringLiteral("监护人\t测试监护员")),
                   QStringLiteral("操作记录的详情没有操作人、监护人：") + page->detailText());

    page->setCategories(only(EventCategory::Cos));
    page->setPlace(1, 2, -1);
    checks->expect(page->runQuery(&error) && page->total() == 1,
                   QStringLiteral("按间隔筛选后不是 1 条"));
    page->setPlace(-1, -1, -1);
    page->setAck(arp::history::AckFilter::Unacked);
    checks->expect(page->runQuery(&error) && page->total() == 2,
                   QStringLiteral("只看未确认不是 2 条"));
    page->setAck(arp::history::AckFilter::Any);
    page->setKeyword(QStringLiteral("开关二"));
    checks->expect(page->runQuery(&error) && page->total() == 1,
                   QStringLiteral("关键字筛选不是 1 条"));
    page->setKeyword(QString());
    page->setCategories(QList<EventCategory>()
                        << EventCategory::Cos << EventCategory::Soe << EventCategory::Limit);
    page->setLevel(EventLevel::Accident);
    checks->expect(page->runQuery(&error) && page->total() == 3,
                   QStringLiteral("选事故级别后不是 3 条（越限不参与）"));
    page->setLevel(EventLevel::Any);
    page->setCategories(only(EventCategory::UserLogin));
    page->setAck(arp::history::AckFilter::Acked);
    checks->expect(!page->runQuery(&error), QStringLiteral("没有确认列的类别选了已确认也查了"));
    page->setAck(arp::history::AckFilter::Any);

    QTableView *table = page->findChild<QTableView *>(QStringLiteral("history.eventTable"));
    QSignalSpy spy(page, SIGNAL(locateRequested(int, qint64)));
    page->setCategories(only(EventCategory::Cos));
    page->runQuery(&error);
    emit table->doubleClicked(table->model()->index(0, 0));
    checks->expect(
        spy.size() == 1 &&
            spy.first().at(0).toInt() == static_cast<int>(arp::history::PointKind::Digital) &&
            spy.first().at(1).toLongLong() == 101,
        QStringLiteral("双击遥信变位没有要求定位到遥信 101"));

    QTemporaryDir dir;
    const QString csv = dir.filePath(QStringLiteral("events.csv"));
    page->setCategories(QList<EventCategory>() << EventCategory::Cos << EventCategory::Soe);
    page->runQuery(&error);
    checks->expect(page->exportCsv(csv, &error), QStringLiteral("导出事件失败：") + error);
    QFile file(csv);
    file.open(QIODevice::ReadOnly);
    checks->expect(file.readAll().count("\r\n") == 5, QStringLiteral("导出的事件不是表头加 4 条"));

    // 分页：12 日 520 条，一页 500 条；单类在库里分页，多类归并后分页，第 501 条一样。
    page->setRange(at(12, 0), at(13, 0));
    const QList<EventCategory> groups[] = {only(EventCategory::Cos), QList<EventCategory>()
                                                                         << EventCategory::Cos
                                                                         << EventCategory::Soe};
    for (int g = 0; g < 2; ++g) {
        page->setCategories(groups[g]);
        const bool first = page->runQuery(&error) && page->total() == 520 &&
                           page->pageText() == QStringLiteral("共 520 条，显示第 1～500 条") &&
                           cell(model, 499, 0) == QStringLiteral("2026-01-12 00:00:20:000");
        const bool second = page->nextPage() && page->offset() == 500 && model->rowCount() == 20 &&
                            page->pageText() == QStringLiteral("共 520 条，显示第 501～520 条") &&
                            cell(model, 0, 0) == QStringLiteral("2026-01-12 00:00:19:000");
        const bool back = page->previousPage() && page->offset() == 0;
        checks->expect(
            first && second && back && !page->previousPage(),
            QStringLiteral("分页的边界不对（第 %1 组）：").arg(g + 1) + page->pageText());
    }
}

void checkWindow(arp::history::HistoryWindow *window, Checks *checks) {
    QTabWidget *tabs = window->findChild<QTabWidget *>(QStringLiteral("history.tabs"));
    window->showEvents(only(EventCategory::Soe), EventLevel::Forecast);
    checks->expect(tabs->currentWidget() == window->eventPage() &&
                       window->eventPage()->categories() == only(EventCategory::Soe) &&
                       window->eventPage()->filter().level == EventLevel::Forecast,
                   QStringLiteral("从告警窗打开时没有切到事件页并带上类别和级别"));
    window->showSamples(QList<qint64>() << 1, at(10, 0), at(11, 0), Granularity::Hour);
    arp::history::SamplePage *samples = window->samplePage();
    const bool background = samples->isQuerying();
    const bool settled = QTest::qWaitFor([samples]() { return !samples->isQuerying(); }, 30000);
    checks->expect(tabs->currentWidget() == window->samplePage() && background && settled &&
                       window->samplePage()->tableModel()->rowCount() == 24,
                   QStringLiteral("从曲线打开时没有切到采样值页并在后台查询"));
}

int runCheck(const QStringList &args) {
    QTemporaryDir dir;
    arp::db::Database db;
    QString error;
    if (!dir.isValid() || !buildDatabase(args, dir.path(), &db, &error)) {
        printError(QStringLiteral("建不了临时库：") + error);
        return 1;
    }
    Checks checks;
    arp::history::HistoryWindow window;
    window.setAttribute(Qt::WA_DontShowOnScreen, true);
    window.setDatabase(&db);
    window.show();
    checkPointTree(window.samplePage(), &checks);
    checkSamples(window.samplePage(), &checks);
    checkEvents(window.eventPage(), &checks);
    checkWindow(&window, &checks);

    // 核对 HTOPERATIONLOG 中人工操作记录（CTRLTYPE=101/102）及 ARPSET 遥设记录（CTRLTYPE=206）的 PointKind 与详情映射。
    {
        QString opErr;
        const bool insOk =
            db.exec(QStringLiteral(
                        "INSERT INTO HTOPERATIONLOG (LOCALID, REMOTEID, SITENAME, CTRLSIGID, "
                        "CTRLSIGNAME, CTRLTYPE, OPERTYPE, OPERVALUE, STARTTIME, OPERATIONRESULT, "
                        "FLAGACK) VALUES (9001, 0, '测试站', 201, '测试电压', 101, 1, 10.5, "
                        "'2026-01-15 08:00:00', '人工置数', 0)"),
                    &opErr)
            && db.exec(QStringLiteral(
                           "INSERT INTO HTOPERATIONLOG (LOCALID, REMOTEID, SITENAME, CTRLSIGID, "
                           "CTRLSIGNAME, CTRLTYPE, OPERTYPE, OPERVALUE, STARTTIME, OPERATIONRESULT, "
                           "FLAGACK) VALUES (9002, 0, '测试站', 101, '测试开关', 102, 2, 1, "
                           "'2026-01-15 08:01:00', '人工封锁', 0)"),
                       &opErr)
            && db.exec(QStringLiteral(
                           "INSERT INTO HTOPERATIONLOG (LOCALID, REMOTEID, SITENAME, CTRLSIGID, "
                           "CTRLSIGNAME, CTRLTYPE, OPERTYPE, OPERVALUE, STARTTIME, OPERATIONRESULT, "
                           "FLAGACK) VALUES (9003, 0, '测试站', 7001, '测试有功目标', 206, 1, 50.0, "
                           "'2026-01-15 08:02:00', '执行成功', 0)"),
                       &opErr);
        checks.expect(insOk, QStringLiteral("插入人工操作与遥设测试行失败：") + opErr);
        arp::history::EventPage *ep = window.eventPage();
        ep->setLevel(EventLevel::Any);
        ep->setAck(arp::history::AckFilter::Any);
        ep->setRange(at(15, 0), at(16, 0));
        ep->setCategories(only(EventCategory::Operation));
        ep->setAscending(true);
        const bool qOk = ep->runQuery(&opErr);
        ep->selectRow(2);
        checks.expect(qOk && ep->rows().size() == 3
                          && ep->rows().at(0).pointKind == arp::history::PointKind::Analog
                          && ep->rows().at(0).pointId == 201
                          && ep->rows().at(1).pointKind == arp::history::PointKind::Digital
                          && ep->rows().at(1).pointId == 101
                          && ep->rows().at(2).pointKind == arp::history::PointKind::None
                          && ep->rows().at(2).pointId == 7001
                          && ep->detailText().contains(QStringLiteral("遥设点\t测试有功目标")),
                      QStringLiteral("HTOPERATIONLOG 人工操作(101/102)与遥设(206)的映射不对"));
    }
    // HIS-05：位置筛选排除无站点列的类别（UserLogin/ServerExit）、LIKE 通配符转义与同毫秒主键决胜序。
    {
        QString his05Err;
        const bool insTie =
            db.exec(QStringLiteral(
                        "INSERT INTO HTCOSLOG (LOCALID, REMOTEID, SITENAME, YXID, YXNAME, "
                        "OLDVALUE, NEWVALUE, STARTTIME, MSEC, SITEID, FLAGACK) VALUES "
                        "(9101, 0, '测试站', 101, '100%负载_测试A', 0, 1, '2026-01-16 09:00:00', 50, 1, 0)"),
                    &his05Err)
            && db.exec(QStringLiteral(
                           "INSERT INTO HTCOSLOG (LOCALID, REMOTEID, SITENAME, YXID, YXNAME, "
                           "OLDVALUE, NEWVALUE, STARTTIME, MSEC, SITEID, FLAGACK) VALUES "
                           "(9102, 0, '测试站', 101, '100X负载Y测试B', 0, 1, '2026-01-16 09:00:00', 50, 1, 0)"),
                       &his05Err)
            && db.exec(QStringLiteral(
                           "INSERT INTO USERLOGINFO (LOGID, USERID, USERNAME, LOGTIME, LOGSTATUS) "
                           "VALUES (9103, 1, '测试值班员', '2026-01-16 09:00:00', 1)"),
                       &his05Err);
        checks.expect(insTie, QStringLiteral("插入 HIS-05 测试数据失败：") + his05Err);
        arp::history::EventPage *ep = window.eventPage();
        ep->setRange(at(16, 0), at(17, 0));
        ep->setCategories(QList<EventCategory>() << EventCategory::Cos << EventCategory::UserLogin);
        ep->setPlace(1, -1, -1);
        ep->setKeyword(QString());
        checks.expect(ep->runQuery(&his05Err) && ep->total() == 2,
                      QStringLiteral("按厂站筛选时未剔除无厂站列的 UserLogin 类别：")
                          + QString::number(ep->total()));
        ep->setAscending(false);
        checks.expect(ep->rows().size() == 2
                          && ep->rows().at(0).content.contains(QStringLiteral("测试B"))
                          && ep->rows().at(1).content.contains(QStringLiteral("测试A")),
                      QStringLiteral("同时刻同毫秒记录未按主键 LOCALID 决胜稳定排序"));
        ep->setKeyword(QStringLiteral("100%负载_"));
        checks.expect(ep->runQuery(&his05Err) && ep->total() == 1
                          && ep->rows().at(0).content.contains(QStringLiteral("100%负载_测试A")),
                      QStringLiteral("LIKE 关键字未转义 % 与 _ 通配符"));
        ep->setKeyword(QString());
        ep->setPlace(-1, -1, -1);
    }
    for (int i = 0; i < checks.problems().size(); ++i) {
        printError(checks.problems().at(i));
    }
    if (!checks.problems().isEmpty()) {
        return 1;
    }
    printLine(stdout,
              QStringLiteral("%1: %2 项核对通过").arg(QLatin1String(kProgram)).arg(checks.count()));
    return 0;
}

int runLayoutCheck(const QSize &screen) {
    arp::history::HistoryWindow window;
    window.setAttribute(Qt::WA_DontShowOnScreen, true);
    window.setDatabase(nullptr);
    window.show();
    QApplication::processEvents();
    const qreal ratio = qApp->devicePixelRatio();
    const QSize logical(qRound(screen.width() / ratio), qRound(screen.height() / ratio));
    QStringList problems = arp::ui::LayoutAudit::findProblems(&window, logical);
    QTabWidget *tabs = window.findChild<QTabWidget *>(QStringLiteral("history.tabs"));
    tabs->setCurrentIndex(1);
    QApplication::processEvents();
    problems += arp::ui::LayoutAudit::findProblems(&window, logical);
    const QString where =
        QStringLiteral("%1x%2 缩放 %3").arg(screen.width()).arg(screen.height()).arg(ratio);
    for (int i = 0; i < problems.size(); ++i) {
        printError(where + QStringLiteral("：") + problems.at(i));
    }
    if (!problems.isEmpty()) {
        return 1;
    }
    printLine(stdout, QStringLiteral("%1: 版面检查通过（%2）").arg(QLatin1String(kProgram), where));
    return 0;
}

int runSnap(const QString &target, const QStringList &args) {
    QTemporaryDir dir;
    arp::db::Database db;
    QString error;
    if (!QDir().mkpath(target) || !dir.isValid() || !buildDatabase(args, dir.path(), &db, &error)) {
        printError(QStringLiteral("建不了截图目录或临时库：") + error);
        return 1;
    }
    arp::history::HistoryWindow window;
    window.setAttribute(Qt::WA_DontShowOnScreen, true);
    window.setDatabase(&db);
    window.show();
    arp::history::SamplePage *samples = window.samplePage();
    samples->pointTree()->setChecked(1, true);
    samples->pointTree()->setChecked(3, true);
    samples->setRange(at(10, 0), at(11, 0));
    samples->setGranularity(Granularity::Hour);
    samples->runQuery(&error);
    QApplication::processEvents();
    bool ok = window.grab().save(QDir(target).filePath(QStringLiteral("history-samples.png")));
    arp::history::EventPage *events = window.eventPage();
    window.findChild<QTabWidget *>(QStringLiteral("history.tabs"))->setCurrentWidget(events);
    events->setRange(at(10, 0), at(11, 0));
    events->setCategories(arp::history::allEventCategories());
    events->runQuery(&error);
    events->selectRow(1);
    QApplication::processEvents();
    ok = window.grab().save(QDir(target).filePath(QStringLiteral("history-events.png"))) && ok;
    if (!ok) {
        printError(QStringLiteral("截图保存失败：") + target);
    }
    return ok ? 0 : 1;
}

void printHelp() {
    printLine(
        stdout,
        QStringLiteral(
            "用法：arp_history_check --check <arp_db_sqlite> <01_schema.sql> <夹具.sql>\n"
            "      arp_history_check --layout-check <宽x高>\n"
            "      arp_history_check --snap <目录> <arp_db_sqlite> <01_schema.sql> <夹具.sql>\n"
            "历史数据查询窗口的自检：临时 SQLite 库上核对采样值和事件两页；通过返回 0。\n"
            "  --help     显示本帮助并退出\n"
            "  --version  显示版本并退出"));
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::ui::Metrics::prepareHighDpi();
    QApplication app(argc, argv);
    arp::ui::Palette::applyPaper(&app);
    const QStringList args = QCoreApplication::arguments().mid(1);
    if (args.contains(QStringLiteral("--help"))) {
        printHelp();
        return 0;
    }
    if (args.contains(QStringLiteral("--version"))) {
        printLine(stdout, QStringLiteral("arp_history_check 0.1.0"));
        return 0;
    }
    if (args.size() == 2 && args.at(0) == QLatin1String("--layout-check")) {
        const QStringList parts = args.at(1).split(QLatin1Char('x'));
        const QSize screen(parts.value(0).toInt(), parts.value(1).toInt());
        if (screen.width() < 320 || screen.height() < 240) {
            printError(QStringLiteral("--layout-check 需要「宽x高」，例如 1920x1080"));
            return 2;
        }
        return runLayoutCheck(screen);
    }
    if (args.size() == 4 && args.at(0) == QLatin1String("--check")) {
        return runCheck(args.mid(1));
    }
    if (args.size() == 5 && args.at(0) == QLatin1String("--snap")) {
        return runSnap(args.at(1), args.mid(2));
    }
    printError(QStringLiteral("参数不对（用 --help 查看用法）"));
    return 2;
}
