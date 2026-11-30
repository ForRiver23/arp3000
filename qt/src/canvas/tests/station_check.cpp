#include "arp/canvas/canvas_document.h"
#include "arp/canvas/mock_canvas_data.h"
#include "arp/canvas/runtime_catalog_loader.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_refresher.h"

#include "arp/core/service_launch.h"
#include "arp/realtime/live_data_source.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/db/database.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>

namespace {

namespace rtdb = arp::rtdb;
using namespace arp::canvas;

QTextStream &errorStream()
{
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

int failures = 0;

void expect(bool condition, const QString &what)
{
    if (!condition) {
        errorStream() << QStringLiteral("arp_canvas_station_check: 失败 ") << what << QStringLiteral("\n");
        errorStream().flush();
        ++failures;
    }
}

/* 用 arp_db_sqlite 建一个临时库：先执行建库脚本，再执行合成夹具。 */
bool buildDatabase(const QString &driver, const QString &schema, const QString &fixture,
                   const QString &dir, arp::db::Database *db, QString *error)
{
    const QString ini = dir + QStringLiteral("/station.ini");
    const QString dbPath = dir + QStringLiteral("/station.sqlite");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, dbPath).toUtf8());
    file.close();
    int statements = 0;
    return db->loadFromIni(ini, error) && db->open(error)
        && db->execScript(schema, &statements, error)
        && db->execScript(fixture, &statements, error);
}

const ElementBinding *findBinding(const QList<ElementBinding> &bindings, RuntimeKind kind,
                                  bool (*match)(const ElementBinding &))
{
    for (int i = 0; i < bindings.size(); ++i) {
        if (bindings.at(i).kind == kind && match(bindings.at(i))) {
            return &bindings.at(i);
        }
    }
    return nullptr;
}

/* 样例里绑定某个遥信点的图元编号。 */
QString elementOfYx(const CanvasSceneData &scene, qint64 yxId)
{
    const QList<PointBinding> &all = scene.bindings();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).tableKind == PointTableKind::RtDigital && all.at(i).signalId == yxId) {
            return all.at(i).elementId;
        }
    }
    return QString();
}

bool isBreaker844(const ElementBinding &b) { return b.closedPointId == 4; }
bool isBreaker5133(const ElementBinding &b) { return b.doublePoint && b.closedPointId == 29 && b.openPointId == 30; }
bool isMainTransformer(const ElementBinding &b) { return b.analogPointId == 1; }

void writeYx(qint64 id, double value, qint64 timeTag, qint64 status = 0)
{
    rtdb::DigitalValue yx;
    yx.YXSIGNALID = id;
    yx.REALVALUE = value;
    yx.STATUS = status;
    yx.CURRENTTIMETAG = timeTag;
    rtdb::RtdbMng::instance().writeYx(yx);
}

/* breakLimit 是 scada 判出的越限区（1 上限、2 下限，0 正常）；这里代替 scada 写入断面。 */
void writeYc(qint64 id, double value, qint64 timeTag, qint64 breakLimit = 0, qint64 status = 0)
{
    rtdb::AnalogValue yc;
    yc.YCSIGNALID = id;
    yc.REALVALUE = value;
    yc.STATUS = status;
    yc.CURRENTTIMETAG = timeTag;
    yc.BREAKLIMIT = breakLimit;
    /* BREAKLIMIT 是 scada 回写的断面字段，这里用 updateYcImage 代替 scada 写入。 */
    rtdb::RtdbMng::instance().updateYcImage(yc);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() < 5) {
        expect(false, QStringLiteral("参数：驱动路径 建库脚本 合成夹具 arp_rtdbmng 路径"));
        return 1;
    }
    QTemporaryDir dir;
    QString error;
    arp::db::Database db;
    expect(dir.isValid(), QStringLiteral("临时目录"));
    expect(buildDatabase(args.at(1), args.at(2), args.at(3), dir.path(), &db, &error),
           QStringLiteral("建库与合成夹具：") + error);

    RuntimeCatalog catalog;
    expect(loadRuntimeCatalog(db, MockCanvasData::pictureFileName(), &catalog, &error),
           QStringLiteral("装入运行目录：") + error);
    expect(catalog.remarkByPolicy.value(1).startsWith(QStringLiteral("v2;")),
           "策略 REMARK 版本 2 从配置库装入");
    expect(catalog.tagMarks.size() == 1 && catalog.tagMarks.at(0).x == 9999.0,
           "挂牌只取本画面、未停用的行");
    expect(catalog.digital.value(22).pointType == 2 && catalog.digital.value(22).closedPointId == 29
               && catalog.digital.value(22).openPointId == 30,
           "5133 双点：POINTTYPE=2，合位点 29，分位点 30");
    expect(catalog.analog.value(1).hasTop && catalog.analog.value(1).top == 100.0,
           "遥测 1 的告警上限从配置库装入");
    expect(!catalog.digitalNames.value(22).isEmpty() && !catalog.analogNames.value(1).isEmpty(),
           QStringLiteral("信号描述从配置库装入：遥信 22「%1」，遥测 1「%2」")
               .arg(catalog.digitalNames.value(22), catalog.analogNames.value(1)));
    /* 悬停信息卡用的名称：厂站名、点所在的厂站间隔、遥测单位（STDVALUNIT）、遥设描述（ARPSET）。 */
    expect(catalog.siteNames.value(1) == QStringLiteral("测试光伏电站") &&
               catalog.digitalPlaces.value(4).siteId == 1 &&
               catalog.digitalPlaces.value(4).bayId == 1 &&
               catalog.analogUnits.value(1) == QStringLiteral("°C") &&
               catalog.setNames.value(1) == QStringLiteral("测试遥设 SVG 无功目标"),
           QStringLiteral("信息卡用的厂站、间隔、单位、遥设描述从配置库装入"));
    db.close();

    arp::canvas::CanvasDocument document;
    MockCanvasData::fillSampleDocument(&document);
    /* 测试数据：844 挂上策略 1（合位时隐藏并替换为图形 77）；5150 放到挂牌标志的位置上。
     * 样例版面的坐标由 Opus 定，这里只为了让挂牌匹配。 */
    const QString breakerId = elementOfYx(document.sceneData(), 4);
    const QString tagId = elementOfYx(document.sceneData(), 27);
    QList<CanvasElement> &elements = document.sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements[i].id == breakerId) {
            elements[i].decision.POLID = 1;
        }
        if (elements[i].id == tagId) {
            elements[i].x = 9999.0;
            elements[i].y = 9999.0;
        }
    }
    const QList<ElementBinding> bindings = compileBindings(document.sceneData(), catalog);
    const ElementBinding *breaker = findBinding(bindings, RuntimeKind::Switch, isBreaker844);
    const ElementBinding *dual = findBinding(bindings, RuntimeKind::Switch, isBreaker5133);
    const ElementBinding *transformer = findBinding(bindings, RuntimeKind::Telemetry, isMainTransformer);
    expect(breaker != nullptr, "844 绑定为开关");
    expect(dual != nullptr, "5133 绑定为双点开关");
    expect(transformer != nullptr, "#1 主变绑定为遥测");
    if (breaker == nullptr || dual == nullptr || transformer == nullptr) {
        return 1;
    }

    const QString instance = QStringLiteral("station_check_%1").arg(QCoreApplication::applicationPid());
    QProcess host;
    QString hostProg;
    QStringList hostArgs;
    arp::core::resolveServiceLaunch(args.at(4),
                                    QStringList() << QStringLiteral("--instance") << instance
                                                  << QStringLiteral("--run-for-ms")
                                                  << QStringLiteral("20000"),
                                    &hostProg, &hostArgs);
    host.start(hostProg, hostArgs);
    expect(host.waitForStarted(5000), "宿主进程启动");
    arp::realtime::RtdbLiveDataSource source;
    QElapsedTimer wait;
    wait.start();
    while (!source.attach(instance, &error) && wait.elapsed() < 8000) {
        QThread::msleep(50);
    }
    expect(source.isAttached(), QStringLiteral("附着共享段：") + error);
    if (source.isAttached()) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (qint64 id = 1; id <= 30; ++id) {
            writeYx(id, id == 4 || id == 29 ? 1.0 : 0.0, now);
        }
        writeYc(1, 25.5, now);
        for (qint64 id = 2; id <= 49; ++id) {
            writeYc(id, 0.0, now);
        }

        SldRefresher refresher;
        refresher.setSource(&source);
        refresher.setBindings(bindings);
        refresher.refreshAt(now);
        expect(refresher.stateOf(breaker->elementId).position == SwitchPosition::Closed,
               "844 合位显示为合");
        expect(refresher.stateOf(dual->elementId).position == SwitchPosition::Closed,
               "5133 合位点为 1、分位点为 0 时显示为合");
        // 样例主接线图上 #1 主变油温 1 的量测显示：前缀「油温1」、一位小数、单位 °C（量纲表写的
        // ℃ 在运行目录里换成 °C，unit_text.h）。
        expect(refresher.stateOf(transformer->elementId).text == QStringLiteral("油温1 25.5 °C"),
               QStringLiteral("遥测显示「油温1 25.5 °C」：") +
                   refresher.stateOf(transformer->elementId).text);

        writeYx(29, 0.0, now + 1);
        refresher.refreshAt(now + 1);
        expect(refresher.stateOf(dual->elementId).position == SwitchPosition::Indeterminate,
               "5133 两位都为 0 时为不定");
        expect(refresher.stateOf(dual->elementId).blink, "不定态闪烁");

        writeYc(1, 150.0, now + 2, 1);
        refresher.refreshAt(now + 2);
        expect(refresher.stateOf(transformer->elementId).overLimit, "遥测 150 超过上限 100 显示越限");

        /* 策略驱动：844 合位时策略把它隐藏并替换为图形 77；开关类不接受颜色覆盖。 */
        const DisplayState breakerState = refresher.stateOf(breaker->elementId);
        expect(!breakerState.visible && breakerState.morphFileId == 77,
               "策略：合位时隐藏并替换为图形 77");
        expect(!breakerState.tagged, "844 没有挂牌");
        /* 挂牌：5150 的位置与本画面挂牌标志重合，标志为真，位置与颜色不变。 */
        const DisplayState tagState = refresher.stateOf(tagId);
        expect(tagState.tagged, "5150 与挂牌标志重合时挂牌");
        expect(tagState.position == SwitchPosition::Open && !tagState.interrupted,
               "挂牌不改位置与颜色");

        /* 通讯中断：前置把端口下的点置无效位（quality.h 的 Invalid 0x80），值保持。画面按这一位画
         * 通讯中断：开关在白底块上画最后的位置，遥测显示 ***，顶部提示的点数跟着变。 */
        const qint64 kInvalid = 0x80;
        writeYx(4, 1.0, now + 3, kInvalid);
        writeYc(1, 150.0, now + 3, 1, kInvalid);
        refresher.refreshAt(now + 3);
        const DisplayState outage = refresher.stateOf(breaker->elementId);
        expect(outage.interrupted && outage.position == SwitchPosition::Closed,
               "断面无效位：844 画通讯中断，位置保持合");
        expect(refresher.stateOf(transformer->elementId).text == QStringLiteral("***"),
               "断面无效位：#1 主变遥测显示 ***");
        expect(refresher.interruptedPointCount() == 2, "断面无效位：本画面 2 个点通讯中断");
        writeYx(4, 1.0, now + 4);
        writeYc(1, 25.5, now + 4);
        refresher.refreshAt(now + 4);
        expect(!refresher.stateOf(breaker->elementId).interrupted &&
                   refresher.interruptedPointCount() == 0,
               "召唤刷新后无效位清掉，通讯中断提示收起");
    }
    rtdb::RtdbMng::instance().close();
    if (!host.waitForFinished(25000)) {
        host.kill();
        host.waitForFinished(3000);
    }
    if (failures != 0) {
        return 1;
    }
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_canvas_station_check: 通过\n");
    out.flush();
    return 0;
}
