#include "calc_process.h"

#include "calc_config_source.h"
#include "calc_runner.h"

#include "arp/rtdb/rtdb_mng.h"

#include "arp/db/database.h"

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

volatile std::sig_atomic_t g_stopRequested = 0;

std::string utf8(const QString &text)
{
    return std::string(text.toUtf8().constData());
}

}  // namespace

CalcProcess::CalcProcess(const CalcOptions &options)
    : m_options(options)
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
    CalcRunner runner(&realtime, static_cast<qint64>(m_options.memoryMb) * 1024 * 1024);
    if (!runner.ready(&error)) {
        std::fprintf(stderr, "arp_rtcalc: calculation engine unavailable: %s\n",
                     utf8(error).c_str());
        realtime.close();
        return 4;
    }
    // 配置只在启动时读，装完就关掉连接，运行中不占库的连接。
    arp::db::Database db;
    if (!connectDb(&db, &error)) {
        std::fprintf(stderr, "arp_rtcalc: cannot connect database: %s\n", utf8(error).c_str());
        realtime.close();
        return 3;
    }
    const bool loaded = load(&db, &runner, &error);
    db.close();
    if (!loaded) {
        std::fprintf(stderr, "arp_rtcalc: cannot load calculations: %s\n", utf8(error).c_str());
        realtime.close();
        return 4;
    }
    // 头一轮不把引用后面计算量、引用自己的目标点写成品质无效（见 CalcRunner::prime）。
    runner.prime();
    std::printf("arp_rtcalc instance=%s calculations=%d targets=%d\nARP_READY\n",
                m_options.instance.toUtf8().constData(), runner.calculationCount(),
                runner.targetCount());
    std::fflush(stdout);
    loop(&runner);
    realtime.close();
    return 0;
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

void CalcProcess::loop(CalcRunner *runner)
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
        const int current = realtime.nodeRole();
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
    const qint64 cycles = runner->cycles();
    std::printf("arp_rtcalc stopped cycles=%lld cycleUsAvg=%lld cycleUsMax=%lld writes=%lld "
                "writeFailures=%lld reorders=%d\n",
                static_cast<long long>(cycles),
                static_cast<long long>(cycles > 0 ? busyUs / cycles : 0),
                static_cast<long long>(maxUs), static_cast<long long>(runner->writes()),
                static_cast<long long>(runner->writeFailures()), runner->reorders());
    std::fflush(stdout);
}

}  // namespace scada
}  // namespace arp
