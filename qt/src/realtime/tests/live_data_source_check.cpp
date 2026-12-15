#include "arp/realtime/live_data_source.h"

#include "arp/core/service_launch.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QProcess>
#include <QStringList>
#include <QTextStream>
#include <QThread>

namespace rtdb = arp::rtdb;

namespace {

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
        errorStream() << QStringLiteral("arp_realtime_live_check: 失败 ") << what << QStringLiteral("\n");
        errorStream().flush();
        ++failures;
    }
}

void checkMemory()
{
    using arp::realtime::LivePoint;
    using arp::realtime::MemoryLiveDataSource;
    MemoryLiveDataSource source;
    LivePoint point;
    expect(!source.analog(1001, &point), "未写入的遥测点取不到");
    LivePoint analog;
    analog.value = 12.5;
    analog.status = 0;
    analog.timeTag = 1700000000000LL;
    source.setAnalog(1001, analog);
    expect(source.analog(1001, &point) && point.value == 12.5 && point.timeTag == 1700000000000LL,
           "写入后遥测值与时标可读回");
    LivePoint digital;
    digital.value = 1.0;
    source.setDigital(2001, digital);
    expect(source.digital(2001, &point) && point.value == 1.0, "遥信值可读回");
    expect(!source.digital(1001, &point), "遥测与遥信互不串");
}

void checkDetachedRtdb()
{
    arp::realtime::RtdbLiveDataSource source;
    QString error;
    expect(!source.attach(QStringLiteral("lds_no_host_%1").arg(QCoreApplication::applicationPid()), &error),
           "没有宿主时附着失败");
    expect(!error.isEmpty(), "附着失败给出原因");
    expect(!source.isAttached(), "附着失败后未附着");
    arp::realtime::LivePoint point;
    expect(!source.analog(1001, &point) && !source.digital(2001, &point), "未附着时取不到值");
}

/* 子进程 arp_rtdbmng 建段并常驻；本进程附着后写入断面，再经数据源读回。 */
void checkSharedRoundTrip(const QString &hostExe)
{
    const QString instance = QStringLiteral("lds_check_%1").arg(QCoreApplication::applicationPid());
    QProcess host;
    QString hostProg;
    QStringList hostArgs;
    arp::core::resolveServiceLaunch(hostExe,
                                    QStringList() << QStringLiteral("--instance") << instance
                                                  << QStringLiteral("--run-for-ms")
                                                  << QStringLiteral("8000"),
                                    &hostProg, &hostArgs);
    host.start(hostProg, hostArgs);
    expect(host.waitForStarted(5000), "宿主进程启动");

    arp::realtime::RtdbLiveDataSource source;
    QString error;
    QElapsedTimer timer;
    timer.start();
    while (!source.attach(instance, &error) && timer.elapsed() < 6000) {
        QThread::msleep(50);
    }
    expect(source.isAttached(), QStringLiteral("附着共享段：") + error);
    if (source.isAttached()) {
        rtdb::AnalogValue analog;
        analog.YCSIGNALID = 1001;
        analog.REALVALUE = 12.5;
        analog.STATUS = 0;
        analog.CURRENTTIMETAG = 1700000000000LL;
        expect(rtdb::RtdbMng::instance().writeYc(analog) == rtdb::kOk, "写入遥测断面");
        rtdb::DigitalValue digital;
        digital.YXSIGNALID = 2001;
        digital.REALVALUE = 1.0;
        digital.STATUS = 0;
        digital.CURRENTTIMETAG = 1700000000001LL;
        expect(rtdb::RtdbMng::instance().writeYx(digital) == rtdb::kOk, "写入遥信断面");

        arp::realtime::LivePoint point;
        expect(source.analog(1001, &point) && point.value == 12.5 && point.timeTag == 1700000000000LL,
               "经数据源读回遥测");
        expect(source.digital(2001, &point) && point.value == 1.0, "经数据源读回遥信");
        expect(!source.analog(9999, &point), "未写入的测点取不到");

        // 现场数据心跳：从没写过不算断（这台节点没有前置）；写过又停了超过 10 秒按断（前置停了、崩了）。
        rtdb::RtdbMng &db = rtdb::RtdbMng::instance();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        expect(source.connected(), "没有心跳时附着即连通");
        db.beatData(now - rtdb::kDataSilentMs - 1000);
        expect(!source.connected(), "心跳停了超过 10 秒按实时数据中断");
        // 心跳停着时重新附着（人机定时重连就是这样调的）：分离后按名字接回原段，不会卡在「已打开」。
        expect(source.attach(instance, &error) && source.isAttached(),
               QStringLiteral("心跳停了时重新附着应接回原段：") + error);
        db.beatData(now);
        expect(source.connected(), "心跳恢复后连通");
        expect(source.analog(1001, &point) && point.value == 12.5, "接回原段后值还在");
    }
    rtdb::RtdbMng::instance().close();
    if (!host.waitForFinished(15000)) {
        host.kill();
        host.waitForFinished(3000);
    }
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    checkMemory();
    checkDetachedRtdb();
    {
        arp::realtime::ManualRequest badReq;
        badReq.pointType = 99;
        badReq.pointId = 1;
        badReq.action = 1;
        arp::realtime::MemoryLiveDataSource memSrc;
        arp::realtime::RtdbLiveDataSource detachedSrc;
        expect(!memSrc.requestManual(badReq, nullptr) &&
                   !detachedSrc.requestManual(badReq, nullptr),
               QStringLiteral("UI-26 requestManual 支持 error 为空指针不崩溃"));
    }
    if (args.size() < 2) {
        expect(false, QStringLiteral("缺少 arp_rtdbmng 路径参数"));
    } else {
        checkSharedRoundTrip(args.at(1));
    }
    if (failures != 0) {
        return 1;
    }
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_realtime_live_check: 通过\n");
    out.flush();
    return 0;
}
