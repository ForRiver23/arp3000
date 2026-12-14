/*
 * arp_realtime_window_live_check：实时数据窗口接真实数据路径的端到端自检。
 *
 * 用法：arp_realtime_window_live_check <arp_db_sqlite 驱动> <01_schema.sql> <synthetic_fixture.sql>
 *                                      <arp_rtdbmng>
 *       arp_realtime_window_live_check --help | --version
 *
 * 流程：在临时目录建 SQLite 配置库（合成夹具，另加量纲、计算量和越限记录），起 arp_rtdbmng
 * （实例名带进程号和随机后缀），窗口装入点表目录、接上实时库；往断面写遥测、遥信、遥脉，
 * 核对窗口里的值、品质、时标、越限、未确认；再按 scada 的做法写人工置数，核对值和品质跟着变；
 * 对点页的装置和值来自同一条路径；新增越限记录后增量读到；改点名后「重载」读到新名字。
 * 结束时先关本进程的映射，再 SIGTERM 让宿主正常退出（它最后分离时删掉共享段），
 * Windows 上直接结束。返回 0 表示通过。
 */

#include "arp/core/service_launch.h"
#include "arp/db/database.h"
#include "arp/realtime/live_data_source.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/realtime/point_check_model.h"
#include "arp/realtime/page.h"

#include <QAbstractItemModel>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QRandomGenerator>
#include <QSettings>
#include <QStringList>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>

#include <cstdio>

namespace {

const char kProgramName[] = "arp_realtime_window_live_check";
const char kVersionText[] = "arp_realtime_window_live_check 1.0";

// 页序：遥测、遥信、遥脉、遥控、计算量、越限告警。
const int kAnalogTab = 0;
const int kDigitalTab = 1;
const int kPowerTab = 2;
const int kControlTab = 3;
const int kCalculationTab = 4;
const int kBreakLimitTab = 5;

QStringList failures;

void expect(bool condition, const QString &what)
{
    if (!condition) {
        failures.append(what);
    }
}

bool writeIni(const QString &path, const QString &driver, const QString &database)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const QString body = QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                             .arg(driver, database);
    file.write(body.toUtf8());
    return true;
}

bool exec(arp::db::Database &db, const QString &sql)
{
    QString error;
    if (!db.exec(sql, &error)) {
        failures.append(QStringLiteral("执行失败：%1：%2").arg(sql, error));
        return false;
    }
    return true;
}

// 合成夹具之外再加：遥测 1 的量纲、一个计算量、两条越限记录（序号 1、2）。
bool addRows(arp::db::Database &db)
{
    return exec(db, QStringLiteral("INSERT INTO STDVALUNIT (VALUNITID, VALUNITNAME) VALUES (7, '千伏')"))
           && exec(db, QStringLiteral("UPDATE RTANALOG SET SIGUNITNAMEID = 7, ALARMAVAILBLE = 1, "
                                      "ALARMTOP = 200, ALARMHITOP = 250 WHERE YCSIGNALID = 1"))
           && exec(db, QStringLiteral("UPDATE RTANALOG SET CALCID = 31, REALVALUE = 99.5 "
                                      "WHERE YCSIGNALID = 3"))
           && exec(db, QStringLiteral("INSERT INTO RTCALCULATION (CALCID, SITEID, SIGNALTYPE, SIGNALID) "
                                      "VALUES (31, 1, 1, 3)"))
           && exec(db, QStringLiteral("INSERT INTO HTBREAKLIMITLOG (LOCALID, REMOTEID, SIGTYPE, SIGNALID, "
                                      "SIGNALNAME, BREAKLIMITTYPE, EVENTNAME, STARTTIME, LIMITVALUE, "
                                      "BREAKVALUE, RECOVERD, FLAGACK) VALUES (1, 0, 1, 1, '测试遥测1', 1, "
                                      "'越上限', '2026-11-14 08:00:00', 200, 210, 1, 1)"))
           && exec(db, QStringLiteral("INSERT INTO HTBREAKLIMITLOG (LOCALID, REMOTEID, SIGTYPE, SIGNALID, "
                                      "SIGNALNAME, BREAKLIMITTYPE, EVENTNAME, STARTTIME, LIMITVALUE, "
                                      "BREAKVALUE, RECOVERD, FLAGACK) VALUES (2, 0, 1, 1, '测试遥测1', 1, "
                                      "'越上限', '2026-11-14 08:05:00', 200, 220, 0, 0)"));
}

bool buildDatabase(arp::db::Database &db, const QString &driver, const QString &schema,
                   const QString &fixture, const QString &dir)
{
    const QString ini = QDir(dir).filePath(QStringLiteral("realtime.ini"));
    QString error;
    if (!writeIni(ini, driver, QDir(dir).filePath(QStringLiteral("realtime.sqlite")))
        || !db.loadFromIni(ini, &error) || !db.open(&error)
        || !db.execScript(schema, nullptr, &error) || !db.execScript(fixture, nullptr, &error)) {
        failures.append(QStringLiteral("建库失败：%1").arg(error));
        return false;
    }
    return addRows(db);
}

// 实时库宿主：实例名带进程号和随机后缀，同机多个工作树同时跑也不撞。
class RtdbHost {
public:
    RtdbHost()
        : m_instance(QStringLiteral("rtwin%1x%2")
                         .arg(QCoreApplication::applicationPid())
                         .arg(QRandomGenerator::global()->bounded(1000000)))
    {
    }

    // 先请宿主正常退出：它最后分离时 Qt 删掉共享段和键文件；直接杀掉会在 Linux 上留下残留段。
    ~RtdbHost()
    {
        if (m_process.state() == QProcess::NotRunning) {
            return;
        }
#ifndef Q_OS_WIN
        m_process.terminate();
        if (m_process.waitForFinished(5000)) {
            return;
        }
#endif
        m_process.kill();
        m_process.waitForFinished(3000);
    }

    bool start(const QString &program)
    {
        QString exe;
        QStringList launchArgs;
        arp::core::resolveServiceLaunch(program,
                                        QStringList()
                                            << QStringLiteral("--instance") << m_instance
                                            << QStringLiteral("--analog") << QStringLiteral("64")
                                            << QStringLiteral("--digital") << QStringLiteral("64")
                                            << QStringLiteral("--power") << QStringLiteral("64")
                                            << QStringLiteral("--run-for-ms")
                                            << QStringLiteral("120000"),
                                        &exe, &launchArgs);
        m_process.start(exe, launchArgs);
        return m_process.waitForStarted(5000);
    }

    QString instance() const
    {
        return m_instance;
    }

private:
    QProcess m_process;
    QString m_instance;
};

bool attach(arp::realtime::RtdbLiveDataSource *live, const QString &instance)
{
    QElapsedTimer timer;
    timer.start();
    QString error;
    while (!live->attach(instance, &error)) {
        if (timer.elapsed() > 10000) {
            failures.append(QStringLiteral("附着实时库失败：%1").arg(error));
            return false;
        }
        QThread::msleep(50);
    }
    return true;
}

int columnOf(arp::realtime::Page *page, int tab, const char *name)
{
    for (int column = 0; column < page->columnCount(tab); ++column) {
        if (page->columnName(tab, column) == QLatin1String(name)) {
            return column;
        }
    }
    return -1;
}

QString cell(arp::realtime::Page *page, int tab, int row, const char *name)
{
    const QAbstractItemModel *model = page->tableView(tab)->model();
    return model->data(model->index(row, columnOf(page, tab, name)), Qt::DisplayRole).toString();
}

QVariant raw(arp::realtime::Page *page, int tab, int row, const char *name)
{
    const QAbstractItemModel *model = page->tableView(tab)->model();
    return model->data(model->index(row, columnOf(page, tab, name)), Qt::UserRole);
}

int rowWithId(arp::realtime::Page *page, int tab, const char *idName, qint64 id)
{
    for (int row = 0; row < page->visibleRowCount(tab); ++row) {
        if (raw(page, tab, row, idName).toLongLong() == id) {
            return row;
        }
    }
    return -1;
}

void writeAnalog(qint64 id, double value, qint64 status, qint64 breakLimit, qint64 when)
{
    arp::rtdb::AnalogValue analog = arp::rtdb::AnalogValue();
    analog.YCSIGNALID = id;
    analog.REALVALUE = value;
    analog.STATUS = status;
    analog.CURRENTTIMETAG = when;
    analog.BREAKLIMIT = breakLimit;
    expect(arp::rtdb::RtdbMng::instance().writeYc(analog) == arp::rtdb::kOk, QStringLiteral("写遥测断面"));
    // 越限状态由 scada 回写断面，这里照它的做法再写一次断面。
    expect(arp::rtdb::RtdbMng::instance().updateYcImage(analog) == arp::rtdb::kOk,
           QStringLiteral("回写遥测越限"));
}

// 目录：五张点表来自配置库，名称、量纲、间隔取配置库里的；越限记录最新的在前。
void checkCatalog(arp::realtime::Page *page, const QString &before)
{
    expect(before == QStringLiteral("数据来源：示例数据"), QStringLiteral("装库前应是示例数据：") + before);
    expect(page->sourceRowCount(kAnalogTab) == 3 && page->sourceRowCount(kDigitalTab) == 2
               && page->sourceRowCount(kPowerTab) == 1 && page->sourceRowCount(kControlTab) == 1
               && page->sourceRowCount(kCalculationTab) == 1
               && page->sourceRowCount(kBreakLimitTab) == 2,
           QStringLiteral("各页行数不是配置库里的"));
    expect(page->sourceText() == QStringLiteral("数据来源：配置库，没有实时数据"),
           QStringLiteral("只接配置库时的数据来源：") + page->sourceText());
    const int analog = rowWithId(page, kAnalogTab, "YCSIGNALID", 1);
    expect(analog >= 0 && cell(page, kAnalogTab, analog, "YCSIGNALNAME") == QStringLiteral("测试遥测1")
               && cell(page, kAnalogTab, analog, "BAYID") == QStringLiteral("测试间隔1")
               && cell(page, kAnalogTab, analog, "REALVALUE") == QStringLiteral("12.5 千伏"),
           QStringLiteral("遥测 1 的名称、间隔、库里的值和量纲不对"));
    expect(cell(page, kControlTab, 0, "CTRLSIGNALNAME") == QStringLiteral("测试遥控1")
               && cell(page, kPowerTab, 0, "YMSIGNALNAME") == QStringLiteral("测试遥脉1"),
           QStringLiteral("遥控、遥脉的名称不是配置库里的"));
    expect(raw(page, kCalculationTab, 0, "CALCID").toLongLong() == 31,
           QStringLiteral("计算量没有装入"));
    expect(raw(page, kBreakLimitTab, 0, "LOCALID").toLongLong() == 2
               && raw(page, kBreakLimitTab, 1, "LOCALID").toLongLong() == 1
               && cell(page, kBreakLimitTab, 0, "RECOVERD") == QStringLiteral("未恢复"),
           QStringLiteral("越限记录不是最新的在前"));
}

// 断面写进去的值、品质、时标、越限、未确认，读一次就到窗口里。
void checkLiveValues(arp::realtime::Page *page)
{
    const qint64 when = QDateTime(QDate(2026, 11, 14), QTime(9, 30, 15)).toMSecsSinceEpoch();
    writeAnalog(1, 220.5, 0, 1, when);
    writeAnalog(2, 7.0, 0x80, 0, when);
    arp::rtdb::DigitalValue digital = arp::rtdb::DigitalValue();
    digital.YXSIGNALID = 1;
    digital.REALVALUE = 1.0;
    digital.CURRENTTIMETAG = when;
    digital.unacked = 1;
    expect(arp::rtdb::RtdbMng::instance().writeYx(digital) == arp::rtdb::kOk
               && arp::rtdb::RtdbMng::instance().updateYxImage(digital) == arp::rtdb::kOk,
           QStringLiteral("写遥信断面"));
    arp::rtdb::PowerValue power = arp::rtdb::PowerValue();
    power.YMSIGNALID = 1;
    power.REALVALUE = 1234.5;
    power.CURRENTTIMETAG = when;
    expect(arp::rtdb::RtdbMng::instance().writePower(power) == arp::rtdb::kOk,
           QStringLiteral("写遥脉断面"));

    page->refreshLive();
    const int analog = rowWithId(page, kAnalogTab, "YCSIGNALID", 1);
    const int invalid = rowWithId(page, kAnalogTab, "YCSIGNALID", 2);
    const int untouched = rowWithId(page, kAnalogTab, "YCSIGNALID", 3);
    expect(cell(page, kAnalogTab, analog, "REALVALUE") == QStringLiteral("220.5 千伏")
               && cell(page, kAnalogTab, analog, "STATUS") == QStringLiteral("正常")
               && cell(page, kAnalogTab, analog, "BREAKLIMIT") == QStringLiteral("越上限")
               && cell(page, kAnalogTab, analog, "CURRENTTIMETAG")
                      == QStringLiteral("2026-11-14 09:30:15"),
           QStringLiteral("遥测 1 没有跟断面：") + cell(page, kAnalogTab, analog, "REALVALUE")
               + QStringLiteral(" / ") + cell(page, kAnalogTab, analog, "BREAKLIMIT"));
    // 打开窗口时实时库里还没有遥测 1：库里存的 12.5 不算上次值，头一个实时值没有上次值和差值。
    expect(!raw(page, kAnalogTab, analog, "VALUEOLD").isValid()
               && !raw(page, kAnalogTab, analog, "DVALUE").isValid(),
           QStringLiteral("头一个实时值不该有上次值、差值"));
    writeAnalog(1, 230.5, 0, 1, when);
    page->refreshLive();
    expect(raw(page, kAnalogTab, analog, "VALUEOLD").toDouble() == 220.5
               && raw(page, kAnalogTab, analog, "DVALUE").toDouble() == 10.0,
           QStringLiteral("值变了以后上次值、差值没有跟着变"));
    writeAnalog(1, 220.5, 0, 1, when);
    page->refreshLive();
    expect(cell(page, kAnalogTab, invalid, "STATUS") == QStringLiteral("无效"),
           QStringLiteral("遥测 2 的品质没有显示无效"));
    expect(cell(page, kAnalogTab, untouched, "CURRENTTIMETAG").isEmpty(),
           QStringLiteral("断面里没有的点不该有时标"));
    expect(!raw(page, kAnalogTab, untouched, "REALVALUE").isValid()
               && cell(page, kAnalogTab, untouched, "STATUS") == QStringLiteral("无效"),
           QStringLiteral("断面里没有的点不该显示配置库里存的旧值：")
               + cell(page, kAnalogTab, untouched, "REALVALUE"));
    const QAbstractItemModel *model = page->tableView(kDigitalTab)->model();
    const int yx = rowWithId(page, kDigitalTab, "YXSIGNALID", 1);
    expect(cell(page, kDigitalTab, yx, "REALVALUE") == QStringLiteral("合")
               && model->data(model->index(yx, 0), Qt::UserRole + 1).toBool(),
           QStringLiteral("遥信 1 没有显示合或没有未确认标志"));
    expect(cell(page, kPowerTab, 0, "REALVALUE") == QStringLiteral("1234.5"),
           QStringLiteral("遥脉没有跟断面：") + cell(page, kPowerTab, 0, "REALVALUE"));
    expect(page->sourceText() == QStringLiteral("数据来源：实时库"),
           QStringLiteral("接上实时库后的数据来源：") + page->sourceText());

    // 确认后（scada 清掉未确认）窗口里的标志也清掉。
    digital.unacked = 0;
    arp::rtdb::RtdbMng::instance().updateYxImage(digital);
    page->refreshLive();
    expect(!model->data(model->index(yx, 0), Qt::UserRole + 1).toBool(),
           QStringLiteral("确认后未确认标志没有清掉"));
}

// 按「当前值」排序后，每秒的实时刷新不挪行（不跳行，右键置数不点错行）；切页签回来时按新值重排一次。
void checkSortStable(arp::realtime::Page *page)
{
    const qint64 when = QDateTime(QDate(2026, 11, 14), QTime(9, 31, 0)).toMSecsSinceEpoch();
    QTableView *view = page->tableView(kAnalogTab);
    writeAnalog(1, 10.0, 0, 0, when);
    writeAnalog(2, 20.0, 0, 0, when);
    page->refreshLive();
    view->sortByColumn(columnOf(page, kAnalogTab, "REALVALUE"), Qt::DescendingOrder);
    const int first = rowWithId(page, kAnalogTab, "YCSIGNALID", 1);
    const int second = rowWithId(page, kAnalogTab, "YCSIGNALID", 2);
    expect(first >= 0 && second >= 0 && second < first,
           QStringLiteral("按当前值降序后遥测 2（20）排在遥测 1（10）前面"));
    writeAnalog(1, 30.0, 0, 0, when);
    page->refreshLive();
    expect(rowWithId(page, kAnalogTab, "YCSIGNALID", 1) == first &&
               rowWithId(page, kAnalogTab, "YCSIGNALID", 2) == second &&
               cell(page, kAnalogTab, first, "REALVALUE").startsWith(QStringLiteral("30")),
           QStringLiteral("实时刷新后行不跳（遥测 1 的值变成 30 仍在原行）"));
    page->setCurrentTab(kDigitalTab);
    page->setCurrentTab(kAnalogTab);
    expect(rowWithId(page, kAnalogTab, "YCSIGNALID", 1) <
               rowWithId(page, kAnalogTab, "YCSIGNALID", 2),
           QStringLiteral("切回页签时按新值重排一次"));
    // 收回排序、恢复前面写的断面，后面的核对照旧。
    view->sortByColumn(-1, Qt::AscendingOrder);
    writeAnalog(1, 220.5, 0, 1, QDateTime(QDate(2026, 11, 14), QTime(9, 30, 15)).toMSecsSinceEpoch());
    writeAnalog(2, 7.0, 0x80, 0, QDateTime(QDate(2026, 11, 14), QTime(9, 30, 15)).toMSecsSinceEpoch());
    page->refreshLive();
}

// 人工置数：scada 执行时一次写断面并设人工状态，品质带置数位。窗口里的值和品质跟着变；取消后恢复。
void checkManualFollows(arp::realtime::Page *page)
{
    arp::rtdb::AnalogValue manual = arp::rtdb::AnalogValue();
    manual.YCSIGNALID = 1;
    manual.REALVALUE = 99.5;
    manual.STATUS = 0x20;
    manual.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    expect(arp::rtdb::RtdbMng::instance().setManualYc(manual, arp::rtdb::ManualStateSet)
               == arp::rtdb::kOk,
           QStringLiteral("写人工置数"));
    page->refreshLive();
    const int analog = rowWithId(page, kAnalogTab, "YCSIGNALID", 1);
    expect(cell(page, kAnalogTab, analog, "REALVALUE") == QStringLiteral("99.5 千伏")
               && cell(page, kAnalogTab, analog, "STATUS") == QStringLiteral("人工置数"),
           QStringLiteral("人工置数后窗口里的值或品质没有跟着变：")
               + cell(page, kAnalogTab, analog, "REALVALUE"));

    manual.REALVALUE = 220.5;
    manual.STATUS = 0;
    arp::rtdb::RtdbMng::instance().setManualYc(manual, arp::rtdb::ManualStateNone);
    page->refreshLive();
    expect(cell(page, kAnalogTab, analog, "REALVALUE") == QStringLiteral("220.5 千伏")
               && cell(page, kAnalogTab, analog, "STATUS") == QStringLiteral("正常"),
           QStringLiteral("取消置数后没有恢复"));
}

// 对点：装置来自配置库，一个装置的遥测、遥信、遥脉、遥控点都在，值与断面一致。
void checkPointCheck(arp::realtime::Page *page)
{
    arp::realtime::PointCheckModel *check = page->pointCheck();
    expect(check->devices() == (QList<qint64>() << 1) && check->deviceTitle(1) == QStringLiteral("测试装置1"),
           QStringLiteral("对点的装置不是配置库里的"));
    check->setDevice(1);
    expect(check->rowCount() == 7
               && check->data(check->index(6, arp::realtime::PointCheckModel::ColumnKind)).toString()
                      == QStringLiteral("遥控")
               && check->data(check->index(6, arp::realtime::PointCheckModel::ColumnName)).toString()
                      == QStringLiteral("测试遥控1"),
           QStringLiteral("测试装置1 应有 3 个遥测、2 个遥信、1 个遥脉、1 个遥控"));
    const int analog = rowWithId(page, kAnalogTab, "YCSIGNALID", 1);
    const QString time = check->data(check->index(0, arp::realtime::PointCheckModel::ColumnTime)).toString();
    expect(check->data(check->index(0, arp::realtime::PointCheckModel::ColumnValue)).toString()
                   == QStringLiteral("220.5 千伏")
               && !time.isEmpty() && time == cell(page, kAnalogTab, analog, "CURRENTTIMETAG"),
           QStringLiteral("对点的值或时标与断面不一致：")
               + check->data(check->index(0, arp::realtime::PointCheckModel::ColumnValue)).toString());
}

// 新的越限记录按序号增量读到，放在最前；改了点名「重载」后读到新名字，断面值仍在。
void checkIncrementAndReload(arp::realtime::Page *page, arp::db::Database &db)
{
    exec(db, QStringLiteral("INSERT INTO HTBREAKLIMITLOG (LOCALID, REMOTEID, SIGTYPE, SIGNALID, "
                            "SIGNALNAME, BREAKLIMITTYPE, EVENTNAME, STARTTIME, LIMITVALUE, BREAKVALUE, "
                            "RECOVERD, FLAGACK) VALUES (3, 0, 1, 1, '测试遥测1', 3, '越上上限', "
                            "'2026-11-14 09:31:00', 250, 260, 0, 0)"));
    page->refreshLive();
    expect(page->sourceRowCount(kBreakLimitTab) == 3
               && raw(page, kBreakLimitTab, 0, "LOCALID").toLongLong() == 3
               && cell(page, kBreakLimitTab, 0, "BREAKLIMITTYPE") == QStringLiteral("越上上限"),
           QStringLiteral("新的越限记录没有增量读到"));

    exec(db, QStringLiteral("UPDATE RTANALOG SET YCSIGNALNAME = '改名遥测1' WHERE YCSIGNALID = 1"));
    page->reload();
    const int analog = rowWithId(page, kAnalogTab, "YCSIGNALID", 1);
    expect(cell(page, kAnalogTab, analog, "YCSIGNALNAME") == QStringLiteral("改名遥测1")
               && cell(page, kAnalogTab, analog, "REALVALUE") == QStringLiteral("220.5 千伏"),
           QStringLiteral("重载后没有读到新点名，或断面值丢了"));
}

int run(const QStringList &args)
{
    QTemporaryDir dir;
    if (!dir.isValid()) {
        failures.append(QStringLiteral("无法建立临时目录"));
        return 1;
    }
    arp::db::Database db;
    if (!buildDatabase(db, args.at(1), args.at(2), args.at(3), dir.path())) {
        return 1;
    }
    RtdbHost host;
    if (!host.start(args.at(4))) {
        failures.append(QStringLiteral("实时库宿主没有起来"));
        return 1;
    }
    arp::realtime::RtdbLiveDataSource live;
    if (!attach(&live, host.instance())) {
        return 1;
    }
    {
        QSettings settings(QDir(dir.path()).filePath(QStringLiteral("realtime.conf")),
                           QSettings::IniFormat);
        arp::realtime::Window window(nullptr, &settings);
        arp::realtime::Page *page = window.page();
        page->setPumpEnabled(false);
        const QString before = page->sourceText();
        QString error;
        expect(page->loadCatalog(&db, &error), QStringLiteral("装入点表失败：") + error);
        checkCatalog(page, before);
        page->setLiveSource(&live);
        checkLiveValues(page);
        checkSortStable(page);
        checkManualFollows(page);
        checkPointCheck(page);
        checkIncrementAndReload(page, db);
    }
    arp::rtdb::RtdbMng::instance().close();
    db.close();
    return failures.isEmpty() ? 0 : 1;
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.contains(QStringLiteral("--help"))) {
        std::printf("用法: %s <arp_db_sqlite 驱动> <01_schema.sql> <synthetic_fixture.sql> <arp_rtdbmng>\n"
                    "      %s --help | --version\n"
                    "建临时配置库、起实时库宿主，核对实时数据窗口的点表目录、断面值、人工置数和越限记录。\n",
                    kProgramName, kProgramName);
        return 0;
    }
    if (args.contains(QStringLiteral("--version"))) {
        std::printf("%s\n", kVersionText);
        return 0;
    }
    if (args.size() != 5) {
        std::fprintf(stderr, "%s: 需要 4 个参数，用 --help 查看用法\n", kProgramName);
        return 2;
    }
    const int code = run(args);
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    for (int i = 0; i < failures.size(); ++i) {
        err << kProgramName << ": " << failures.at(i) << '\n';
    }
    err.flush();
    if (code == 0) {
        QTextStream out(stdout);
        out.setCodec("UTF-8");
        out << kProgramName << QStringLiteral(": 通过\n");
    }
    return code;
}
