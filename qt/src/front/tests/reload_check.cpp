// arp_front_reload_check：前置运行中按端口重装配置。
//
// 起 arp_rtdbmng（实例名带进程号和随机后缀），临时 SQLite 库装合成夹具，两个采集端口指到本机一个
// 没人监听的端口（连不上，通道照常建、反复重连）。本进程按同一实时库启动 FrontRuntime、跟库的配置版本，
// 按统一入口的写法记版本（CFGMODIFYINDEXLOG、RTMODIFYONLINE）并发布到段头，核对：
//   1. 段头没变不重装；
//   2. 改了 2 号端口的轮询间隔：只重建 2 号端口（按新配置），1 号端口照常运行（同一个通道）；
//   3. 改的表前置不用（画面表）：不重装；
//   4. 删了 1 号端口：1 号停掉，2 号照常；
//   5. 新加 3 号端口：起来，2 号照常。

#include "arp/core/service_launch.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/front/config_port_source.h"
#include "arp/front/front_runtime.h"
#include "arp/front/port_channel.h"
#include "arp/front/testing/check_config.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRandomGenerator>
#include <QtCore/QStringList>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThread>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QTcpServer>

#include <functional>

namespace {

const char kCheckName[] = "arp_front_reload_check";
const int kWaitMs = 10000;

using arp::DbParam;

bool fail(const QString& step)
{
    arp::front::writeErrorLine(kCheckName, step);
    return false;
}

bool pumpUntil(const std::function<bool()>& done, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return true;
}

// 实时库宿主进程：实例名带进程号和随机后缀，多个工作树同时跑也不撞。
class RtdbHost {
public:
    RtdbHost()
        : m_instance(QStringLiteral("arprl%1x%2")
                         .arg(QCoreApplication::applicationPid())
                         .arg(QRandomGenerator::global()->bounded(1000000)))
    {
    }

    // 先请宿主正常退出（Linux 上直接杀掉会留下无人挂接的共享段）。
    ~RtdbHost()
    {
        if (m_process.state() == QProcess::NotRunning) {
            return;
        }
#ifndef Q_OS_WIN
        m_process.terminate();
        if (m_process.waitForFinished(3000)) {
            return;
        }
#endif
        m_process.kill();
        m_process.waitForFinished(2000);
    }

    bool start()
    {
        QStringList args;
        args << QStringLiteral("--instance") << m_instance << QStringLiteral("--analog")
             << QStringLiteral("32") << QStringLiteral("--digital") << QStringLiteral("32")
             << QStringLiteral("--power") << QStringLiteral("32") << QStringLiteral("--run-for-ms")
             << QStringLiteral("120000");
        QString program;
        QStringList launchArgs;
        arp::core::resolveServiceLaunch(QStringLiteral(ARP_FRONT_RTDBMNG_PATH), args, &program,
                                        &launchArgs);
        m_process.start(program, launchArgs);
        if (!m_process.waitForStarted(kWaitMs)) {
            return false;
        }
        arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
        const std::string name = m_instance.toStdString();
        const bool ready =
            pumpUntil([&db, &name]() { return db.attachShared(name) == arp::rtdb::kOk; }, kWaitMs);
        db.close();
        return ready;
    }

    const QString& instance() const
    {
        return m_instance;
    }

private:
    QProcess m_process;
    QString m_instance;
};

bool writeText(const QString& path, const QString& text)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write(text.toUtf8());
    return true;
}

// 本机一个没人监听的端口：先占住拿到号，再放开。
quint16 closedPort()
{
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost, 0)) {
        return 0;
    }
    const quint16 port = server.serverPort();
    server.close();
    return port;
}

// 建库、装夹具，两个采集端口改指本机没人监听的端口。
bool buildDatabase(const QString& dir, QString* dbIni, arp::db::Database* db)
{
    *dbIni = QDir(dir).filePath(QStringLiteral("reload_db.ini"));
    const QString body =
        QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
            .arg(QStringLiteral(ARP_FRONT_DB_DRIVER))
            .arg(QDir(dir).filePath(QStringLiteral("reload.db")));
    if (!writeText(*dbIni, body)) {
        return fail(QStringLiteral("无法写入临时数据库配置"));
    }
    QString error;
    int statements = 0;
    const quint16 port = closedPort();
    QList<DbParam> address;
    address << DbParam::text(QHostAddress(QHostAddress::LocalHost).toString())
            << DbParam::integerParam(port);
    if (port == 0 || !db->loadFromIni(*dbIni, &error) || !db->open(&error)
        || !db->execScript(QStringLiteral(ARP_FRONT_DB_SCHEMA), &statements, &error)
        || !db->execScript(QStringLiteral(ARP_FRONT_DB_FIXTURE), &statements, &error)
        || !db->execParams(QStringLiteral("UPDATE \"CFGCOMMPORT\" SET \"PARANETADDR\" = ?, "
                                          "\"PARANETADDRB\" = NULL, \"PARANETPORT\" = ?"),
                           address, &error)) {
        return fail(QStringLiteral("建库失败：") + error);
    }
    return true;
}

// 按统一入口的写法记一个版本：CFGMODIFYINDEXLOG 一行，RTMODIFYONLINE 每张表一行；再发布到段头。
bool publishVersion(arp::db::Database* db, qint64 version, const QStringList& tables)
{
    QString error;
    QList<DbParam> index;
    index << DbParam::integerParam(version) << DbParam::integerParam(version);
    if (!db->execParams(QStringLiteral("INSERT INTO CFGMODIFYINDEXLOG (ID, INDEXID, MODIFYTIME, "
                                       "SAVEHISTORY, MODIFYUSER, SAVEUSER, INDEXTYPE) VALUES "
                                       "(?, ?, '2026-11-19 10:00:00', 1, 'check', 'check', 2)"),
                        index, &error)) {
        return fail(QStringLiteral("记不了版本：") + error);
    }
    for (int i = 0; i < tables.size(); ++i) {
        QList<DbParam> row;
        row << DbParam::integerParam(version * 100 + i) << DbParam::text(tables.at(i))
            << DbParam::integerParam(version);
        if (!db->execParams(QStringLiteral("INSERT INTO RTMODIFYONLINE (ID, TABLETYPE, TABLENAME, "
                                           "RECORDID, MODIFYTIME, UPDATEDBVERSION, MODIFYTYPE, "
                                           "DBTYPE) VALUES (?, 0, ?, 0, '2026-11-19 10:00:00', ?, "
                                           "2, 0)"),
                            row, &error)) {
            return fail(QStringLiteral("记不了改过的表：") + error);
        }
    }
    if (arp::rtdb::RtdbMng::instance().publishConfigVersion(version) != arp::rtdb::kOk) {
        return fail(QStringLiteral("发布不了配置版本"));
    }
    return true;
}

bool exec(arp::db::Database* db, const QString& sql)
{
    QString error;
    if (!db->exec(sql, &error)) {
        return fail(QStringLiteral("改库失败：") + error);
    }
    return true;
}

bool runReload(arp::front::FrontRuntime& runtime, arp::db::Database* db)
{
    using arp::front::PortChannel;
    PortChannel* const one = runtime.channel(1);
    PortChannel* const two = runtime.channel(2);
    if (runtime.channelCount() != 2 || one == nullptr || two == nullptr) {
        return fail(QStringLiteral("启动后应有 1、2 两个采集端口，有 %1 个").arg(runtime.channelCount()));
    }
    if (runtime.pollConfiguration() || runtime.configReloads() != 0) {
        return fail(QStringLiteral("段头没变也重装了"));
    }

    // 2. 只改 2 号端口：2 号按新配置重建，1 号照常。
    if (!exec(db, QStringLiteral("UPDATE \"CFGCOMMPORT\" SET \"POLLINGINTV\" = 2000 "
                                 "WHERE \"PORTID\" = 2"))
        || !publishVersion(db, 1, QStringList() << QStringLiteral("CFGCOMMPORT"))) {
        return false;
    }
    if (!runtime.pollConfiguration() || runtime.configReloads() != 1) {
        return fail(QStringLiteral("改了 2 号端口没有重装"));
    }
    PortChannel* const rebuilt = runtime.channel(2);
    if (runtime.channel(1) != one || rebuilt == nullptr || rebuilt == two
        || rebuilt->config().port.POLLINGINTV != 2000) {
        return fail(QStringLiteral("只改 2 号端口时应只重建 2 号（按新的轮询间隔），1 号照常"));
    }

    // 3. 改的表前置不用：不重装。
    if (!publishVersion(db, 2, QStringList() << QStringLiteral("PICFILEINFO"))) {
        return false;
    }
    if (runtime.pollConfiguration() || runtime.configReloads() != 1) {
        return fail(QStringLiteral("改的是画面表，前置也重装了"));
    }

    // 4. 删 1 号端口：1 号停掉，2 号照常。
    if (!exec(db, QStringLiteral("DELETE FROM \"CFGCOMMPORT\" WHERE \"PORTID\" = 1"))
        || !publishVersion(db, 3, QStringList() << QStringLiteral("CFGCOMMPORT"))) {
        return false;
    }
    if (!runtime.pollConfiguration() || runtime.channel(1) != nullptr
        || runtime.channel(2) != rebuilt || runtime.channelCount() != 1) {
        return fail(QStringLiteral("删了 1 号端口后应只剩 2 号，且 2 号不重建"));
    }

    // 5. 新加 3 号端口：起来，2 号照常。
    if (!exec(db, QStringLiteral(
                      "INSERT INTO \"CFGCOMMPORT\" (\"PORTID\", \"PORTNAME\", \"NODEALIAID\", "
                      "\"PORTINSECTID\", \"PORTTYPE\", \"PORTPROTOCOLID\", \"PORTLOGICID\", "
                      "\"IFOPENED\", \"PARANETPORT\", \"PARANETADDR\", \"POLLINGINTV\") "
                      "SELECT 3, '合成端口新加', \"NODEALIAID\", \"PORTINSECTID\", \"PORTTYPE\", "
                      "\"PORTPROTOCOLID\", 103, \"IFOPENED\", \"PARANETPORT\", \"PARANETADDR\", "
                      "\"POLLINGINTV\" FROM \"CFGCOMMPORT\" WHERE \"PORTID\" = 2"))
        || !publishVersion(db, 4, QStringList() << QStringLiteral("CFGCOMMPORT"))) {
        return false;
    }
    if (!runtime.pollConfiguration() || runtime.channel(3) == nullptr
        || runtime.channel(2) != rebuilt || runtime.channelCount() != 2
        || runtime.configReloads() != 3) {
        return fail(QStringLiteral("新加 3 号端口后应起来，2 号不重建"));
    }

    // 5b. 仅改动挂牌表 HISSIGNDATA：只触发轻量五防重载，绝不重读全库端口或重建采集通道。
    PortChannel* const added3 = runtime.channel(3);
    if (!publishVersion(db, 5, QStringList() << QStringLiteral("HISSIGNDATA"))) {
        return false;
    }
    if (!runtime.pollConfiguration() || runtime.channel(2) != rebuilt
        || runtime.channel(3) != added3 || runtime.channelCount() != 2
        || runtime.configReloads() != 4) {
        return fail(QStringLiteral("仅改 HISSIGNDATA 时应轻量化重载五防，不得重建任何采集通道"));
    }

    // 6. 主备角色联动：切备机后停掉采集通道、期间配置变更只缓存不建连，升主后按最新配置激活。
    if (!runtime.isActive()) {
        return fail(QStringLiteral("切备机前前置应处于激活态"));
    }
    if (arp::rtdb::RtdbMng::instance().setNodeRole(arp::rtdb::NodeRoleStandby) != arp::rtdb::kOk) {
        return fail(QStringLiteral("设置备机角色失败"));
    }
    if (!runtime.pollNodeRole() || runtime.isActive() || runtime.channelCount() != 0) {
        return fail(QStringLiteral("切为备机后应停掉全部采集通道并进入待命态"));
    }
    if (!exec(db, QStringLiteral("UPDATE \"CFGCOMMPORT\" SET \"POLLINGINTV\" = 3000 "
                                 "WHERE \"PORTID\" = 2"))
        || !publishVersion(db, 6, QStringList() << QStringLiteral("CFGCOMMPORT"))) {
        return false;
    }
    if (!runtime.pollConfiguration() || runtime.isActive() || runtime.channelCount() != 0) {
        return fail(QStringLiteral("备机期间配置变更应只缓存，不得建立采集通道"));
    }
    if (arp::rtdb::RtdbMng::instance().setNodeRole(arp::rtdb::NodeRoleMaster) != arp::rtdb::kOk) {
        return fail(QStringLiteral("设置主机角色失败"));
    }
    if (!runtime.pollNodeRole() || !runtime.isActive() || runtime.channelCount() != 2
        || runtime.channel(2) == nullptr || runtime.channel(2)->config().port.POLLINGINTV != 3000) {
        return fail(QStringLiteral("升主后应按备机期间缓存的最新配置启动全部采集通道"));
    }
    arp::rtdb::RtdbMng::instance().setNodeRole(arp::rtdb::NodeRoleUnknown);

    // 7. 后台线程异步重装（pollConfigurationAsync）：主线程事件循环不被阻塞，完成后原子重建变更端口。
    const int reloadsBeforeAsync = runtime.configReloads();
    PortChannel* const ch3Before = runtime.channel(3);
    if (!exec(db, QStringLiteral("UPDATE \"CFGCOMMPORT\" SET \"POLLINGINTV\" = 4500 "
                                 "WHERE \"PORTID\" = 2"))
        || !publishVersion(db, 7, QStringList() << QStringLiteral("CFGCOMMPORT"))) {
        return false;
    }
    if (!runtime.pollConfigurationAsync()) {
        return fail(QStringLiteral("后台异步重装未能启动"));
    }
    const bool asyncDone = pumpUntil(
        [&runtime, reloadsBeforeAsync]() {
            return !runtime.isConfigReloading() && runtime.configReloads() == reloadsBeforeAsync + 1;
        },
        kWaitMs);
    if (!asyncDone || runtime.channel(2) == nullptr
        || runtime.channel(2)->config().port.POLLINGINTV != 4500
        || runtime.channel(3) != ch3Before) {
        return fail(QStringLiteral("后台异步重装完成后 2 号端口应按新配置 4500 重建，3 号端口照常"));
    }

    // 8. COMM-13 回归：热重载失败时不得推进 ConfigWatch 已加载版本（带退避抑制紧循环），故障消除后同版本自动重试成功。
    const int reloadsBeforeFail = runtime.configReloads();
    if (!exec(db, QStringLiteral("UPDATE \"CFGCOMMPORT\" SET \"POLLINGINTV\" = 'NOT_AN_INT' "
                                 "WHERE \"PORTID\" = 2"))
        || !publishVersion(db, 8, QStringList() << QStringLiteral("CFGCOMMPORT"))) {
        return false;
    }
    if (!runtime.pollConfigurationAsync()) {
        return fail(QStringLiteral("COMM-13: 注入故障版本 8 后未能启动后台重装"));
    }
    const bool failDone = pumpUntil([&runtime]() { return !runtime.isConfigReloading(); }, kWaitMs);
    if (!failDone || runtime.configReloads() != reloadsBeforeFail) {
        return fail(QStringLiteral("COMM-13: 故障版本 8 重装失败不应增加 configReloads 计数"));
    }
    // 紧接着立即再调 pollConfigurationAsync()，同代次正处于指数退避窗口内，应返回 false 不疯狂拉线程。
    if (runtime.pollConfigurationAsync()) {
        return fail(QStringLiteral("COMM-13: 同代次重装失败后退避期内不应立即重复拉起后台线程"));
    }
    // 修复数据库列内容但【不】发布新版本号（保持版本 8）：直接调 pollConfiguration() 必须重试版本 8 并生效！
    if (!exec(db, QStringLiteral("UPDATE \"CFGCOMMPORT\" SET \"POLLINGINTV\" = 5200 "
                                 "WHERE \"PORTID\" = 2"))) {
        return false;
    }
    if (!runtime.pollConfiguration() || runtime.configReloads() != reloadsBeforeFail + 1
        || runtime.channel(2) == nullptr
        || runtime.channel(2)->config().port.POLLINGINTV != 5200) {
        return fail(QStringLiteral("COMM-13: 瞬时故障恢复后未能在不升版情况下重试应用版本 8"));
    }
    return true;
}

bool runCheck()
{
    QTemporaryDir dir;
    if (!dir.isValid()) {
        return fail(QStringLiteral("无法创建临时目录"));
    }
    arp::db::Database db;
    QString dbIni;
    if (!buildDatabase(dir.path(), &dbIni, &db)) {
        return false;
    }
    RtdbHost host;
    if (!host.start()) {
        return fail(QStringLiteral("实时库宿主没有起来"));
    }
    arp::front::ConfigPortSource source(dbIni);
    arp::front::FrontRuntime runtime;
    QString error;
    if (!runtime.start(host.instance(), source, &error)) {
        return fail(error);
    }
    bool ok = runtime.watchConfiguration(dbIni, &error);
    if (!ok) {
        fail(QStringLiteral("跟不了库的配置版本：") + error);
    }
    ok = ok && runReload(runtime, &db);
    runtime.stop();
    arp::rtdb::RtdbMng::instance().close();
    return ok;
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments(kCheckName, "用法：arp_front_reload_check [选项]",
                                         &exitCode)) {
        return exitCode;
    }
    if (!runCheck()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral("arp_front_reload_check: 通过（改端口只重建该端口、"
                                           "无关的表不重装、删端口停掉、新端口起来）\n"));
    return 0;
}
