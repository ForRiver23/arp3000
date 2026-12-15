#include "calc_process.h"

#include "calc_config_source.h"
#include "calc_runner.h"

#include "arp/rtdb/rtdb_mng.h"

#include "arp/db/database.h"
#include "arp/operate/config_watch.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QThread>

#include <csignal>
#include <cstdio>
#include <string>

namespace arp {
namespace scada {
namespace {

const int kStartupTimeoutMs = 30000;
const int kRetryMs = 200;
// 在线改了配置、库却连不上或重载失败时，隔这么久自动重试。
const qint64 kConfigRetryMs = 1000;

volatile std::sig_atomic_t g_stopRequested = 0;

std::string utf8(const QString &text)
{
    return std::string(text.toUtf8().constData());
}

}  // namespace

CalcProcess::CalcProcess(const CalcOptions &options)
    : m_options(options)
    , m_doneCycles(0)
    , m_doneWrites(0)
    , m_doneFailures(0)
{
}

void CalcProcess::requestStop()
{
    g_stopRequested = 1;
}

int CalcProcess::run()
{
    QString error;
    if (!attachRealtime(&error)) {
        std::fprintf(stderr, "arp_rtcalc: %s\n", utf8(error).c_str());
        return 2;
    }
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    // 配置在启动时读，装完就关掉连接，运行中不占库的连接；在线改了配置时再连一次。
    arp::db::Database db;
    if (!connectDb(&db, &error)) {
        std::fprintf(stderr, "arp_rtcalc: cannot connect database: %s\n", utf8(error).c_str());
        realtime.close();
        return 3;
    }
    arp::operate::ConfigWatch watch(CalcConfigSource::tables());
    markLoaded(&db, &watch);
    std::unique_ptr<CalcRunner> runner = build(&db, &error);
    db.close();
    if (!runner) {
        std::fprintf(stderr, "arp_rtcalc: %s\n", utf8(error).c_str());
        realtime.close();
        return 4;
    }
    std::printf("arp_rtcalc instance=%s calculations=%d targets=%d\nARP_READY\n",
                m_options.instance.toUtf8().constData(), runner->calculationCount(),
                runner->targetCount());
    std::fflush(stdout);
    loop(&runner, &watch);
    realtime.close();
    return 0;
}

std::unique_ptr<CalcRunner> CalcProcess::build(arp::db::Database *db, QString *error)
{
    std::unique_ptr<CalcRunner> runner;
    runner.reset(new CalcRunner(&rtdb::RtdbMng::instance(),
                                static_cast<qint64>(m_options.memoryMb) * 1024 * 1024));
    QString why;
    if (!runner->ready(&why)) {
        *error = QStringLiteral("calculation engine unavailable: %1").arg(why);
        return std::unique_ptr<CalcRunner>();
    }
    if (!load(db, runner.get(), &why)) {
        *error = QStringLiteral("cannot load calculations: %1").arg(why);
        return std::unique_ptr<CalcRunner>();
    }
    // 头一轮不把引用后面计算量、引用自己的目标点写成品质无效（见 CalcRunner::prime）；重装后的新计算器
    // 也从目标点断面接上一轮的结果，自引用的计算量接着算，不从头来。
    runner->prime();
    return runner;
}

void CalcProcess::followConfig(std::unique_ptr<CalcRunner> *runner,
                               arp::operate::ConfigWatch *watch)
{
    const rtdb::ConfigStamp stamp = rtdb::RtdbMng::instance().configStamp();
    if (!watch->changed(stamp.generation)) {
        return;
    }
    // 库连不上时段头一直显示「变了」：隔 kConfigRetryMs 再连，不每轮都连。
    if (m_configRetry.isValid() && !m_configRetry.hasExpired(kConfigRetryMs)) {
        return;
    }
    arp::db::Database db;
    QString error;
    QString why;
    if (!db.loadFromIni(m_options.dbConfigPath, &error) || !db.open(&error)) {
        m_configRetry.start();
        std::fprintf(stderr, "arp_rtcalc: configuration changed but the database is not reachable, "
                             "will retry: %s\n",
                     utf8(error).c_str());
        return;
    }
    m_configRetry.invalidate();
    if (!watch->needsReload(stamp.generation, stamp.version, &db, &why, &error)) {
        if (!error.isEmpty()) {
            m_configRetry.start();
            std::fprintf(stderr, "arp_rtcalc: cannot tell what the configuration change "
                                 "touched, will retry: %s\n",
                         utf8(error).c_str());
        }
        return;
    }
    // SCADA-06：先采样本次即将装载的目标版本，仅在 build() 确认成功后推进 watch 版本，避免瞬时库断永久丢重载。
    const quint32 targetGeneration = stamp.generation;
    qint64 targetVersion = 0;
    QString verErr;
    if (!arp::operate::readConfigVersion(&db, &targetVersion, &verErr)) {
        targetVersion = targetGeneration != 0 ? stamp.version : -1;
    }
    std::unique_ptr<CalcRunner> fresh = build(&db, &error);
    if (!fresh) {
        m_configRetry.start();
        std::fprintf(stderr,
                     "arp_rtcalc: configuration reload failed, keeping the old one (will retry): %s\n",
                     utf8(error).c_str());
        return;
    }
    watch->reloaded(targetGeneration, targetVersion);
    m_doneCycles += (*runner)->cycles();
    m_doneWrites += (*runner)->writes();
    m_doneFailures += (*runner)->writeFailures();
    *runner = std::move(fresh);
    std::printf("arp_rtcalc configuration reloaded (%s): calculations=%d targets=%d\n",
                utf8(why).c_str(), (*runner)->calculationCount(), (*runner)->targetCount());
    std::fflush(stdout);
}

void CalcProcess::markLoaded(arp::db::Database *db, arp::operate::ConfigWatch *watch)
{
    const rtdb::ConfigStamp stamp = rtdb::RtdbMng::instance().configStamp();
    qint64 version = 0;
    QString error;
    if (!arp::operate::readConfigVersion(db, &version, &error)) {
        version = stamp.generation != 0 ? stamp.version : -1;
    }
    watch->markLoaded(stamp.generation, version);
}

bool CalcProcess::attachRealtime(QString *error)
{
    const std::string name = m_options.instance.toStdString();
    QElapsedTimer clock;
    clock.start();
    for (;;) {
        const rtdb::WriteStatus status = rtdb::RtdbMng::instance().attachShared(name);
        if (status == rtdb::kOk) {
            return true;
        }
        if (clock.elapsed() > kStartupTimeoutMs || g_stopRequested != 0) {
            *error = QStringLiteral("cannot attach realtime segment, status=%1")
                         .arg(static_cast<int>(status));
            return false;
        }
        QThread::msleep(100);
    }
}

bool CalcProcess::connectDb(arp::db::Database *db, QString *error)
{
    QElapsedTimer clock;
    clock.start();
    while (!db->loadFromIni(m_options.dbConfigPath, error) || !db->open(error)) {
        if (clock.elapsed() > kStartupTimeoutMs || g_stopRequested != 0) {
            return false;
        }
        QThread::msleep(kRetryMs);
    }
    return true;
}

bool CalcProcess::load(arp::db::Database *db, CalcRunner *runner, QString *error)
{
    CalcLoadReport report;
    if (!CalcConfigSource::load(db, m_options.syntax, runner, &report, error)) {
        return false;
    }
    for (int i = 0; i < report.problems.size(); ++i) {
        std::fprintf(stderr, "arp_rtcalc: skipped %s\n", utf8(report.problems.at(i)).c_str());
    }
    std::printf("arp_rtcalc loaded functions=%d calculations=%d targets=%d skipped=%d "
                "memoryKb=%lld\n",
                report.functions, report.calculations, report.targets,
                static_cast<int>(report.problems.size()),
                static_cast<long long>(runner->memoryInUse() / 1024));
    std::fflush(stdout);
    return true;
}

void CalcProcess::loop(std::unique_ptr<CalcRunner> *runnerSlot, arp::operate::ConfigWatch *watch)
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    QElapsedTimer clock;
    clock.start();
    qint64 nextMs = 0;
    int role = -1;
    qint64 busyUs = 0;
    qint64 maxUs = 0;
    while (g_stopRequested == 0) {
        if (m_options.runForMs > 0 && clock.elapsed() >= m_options.runForMs) {
            break;
        }
        // 备机也跟着重装：升主时配置已经是新的。
        followConfig(runnerSlot, watch);
        CalcRunner *runner = runnerSlot->get();
        const int current = realtime.redundantMode()
                                ? realtime.effectiveNodeRole(rtdb::RtdbMng::monotonicNowMs())
                                : realtime.nodeRole();
        if (current != role) {
            // 由备变主（或主备节点退出）：断面是主机同步过来的，下一轮每个目标点都写一次。
            if (role == rtdb::NodeRoleStandby) {
                runner->forgetWritten();
                runner->prime();
            }
            role = current;
            std::printf("arp_rtcalc role=%d\n", role);
            std::fflush(stdout);
        }
        if (role != rtdb::NodeRoleStandby) {
            const qint64 startNs = clock.nsecsElapsed();
            runner->runCycle(QDateTime::currentMSecsSinceEpoch());
            const qint64 costUs = (clock.nsecsElapsed() - startNs) / 1000;
            busyUs += costUs;
            maxUs = qMax(maxUs, costUs);
        }
        nextMs += m_options.periodMs;
        const qint64 restMs = nextMs - clock.elapsed();
        if (restMs > 0) {
            QThread::msleep(static_cast<unsigned long>(restMs));
        } else {
            nextMs = clock.elapsed();
        }
    }
    const CalcRunner *runner = runnerSlot->get();
    const qint64 cycles = m_doneCycles + runner->cycles();
    std::printf("arp_rtcalc stopped cycles=%lld cycleUsAvg=%lld cycleUsMax=%lld writes=%lld "
                "writeFailures=%lld reorders=%d\n",
                static_cast<long long>(cycles),
                static_cast<long long>(cycles > 0 ? busyUs / cycles : 0),
                static_cast<long long>(maxUs),
                static_cast<long long>(m_doneWrites + runner->writes()),
                static_cast<long long>(m_doneFailures + runner->writeFailures()),
                runner->reorders());
    std::fflush(stdout);
}

}  // namespace scada
}  // namespace arp
