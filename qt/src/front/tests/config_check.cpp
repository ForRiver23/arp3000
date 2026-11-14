// arp_front_config_check：前置端口配置来源自检。
// 在临时 SQLite 库上建库、装入前置合成夹具（tests/front_synthetic_fixture.sql，全部是合成数据），
// 经 ConfigPortSource 装载，核对两个端口的类型、装置双网列、点、遥控，以及遥控超时取自 SYSINFOTABLE。
// 用法：arp_front_config_check（路径由构建系统给）。全部通过返回 0。

#include "arp/front/config_port_source.h"
#include "arp/front/ini_port_config_source.h"
#include "arp/front/port_config.h"

#include "arp/config/config_loader.h"
#include "arp/config/config_lookup.h"
#include "arp/db/database.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtCore/QStringList>
#include <QtCore/QTextStream>

#include <cstdio>
#include <string>
#include <vector>

namespace {

const char kCheckName[] = "arp_front_config_check";

bool fail(const char *step)
{
    std::fprintf(stderr, "%s: %s\n", kCheckName, step);
    return false;
}

bool writeDbIni(const QString &path, const QString &driverPath, const QString &dbPath)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    QString body;
    body += QLatin1String("driver=sqlite\n");
    body += QLatin1String("library=") + driverPath + QLatin1Char('\n');
    body += QLatin1String("host=\nport=0\n");
    body += QLatin1String("database=") + dbPath + QLatin1Char('\n');
    body += QLatin1String("user=\n");
    file.write(body.toUtf8());
    return true;
}

const arp::front::PortConfig *portById(const QVector<arp::front::PortConfig> &ports, qint64 portId)
{
    for (int i = 0; i < ports.size(); ++i) {
        if (ports.at(i).port.PORTID == portId) {
            return &ports.at(i);
        }
    }
    return nullptr;
}

bool hasPoint(const arp::front::PortConfig &port, arp::protocol::PointRole kind, int pointId,
              qint64 signalId)
{
    for (int i = 0; i < port.points.size(); ++i) {
        const arp::front::PointBinding &point = port.points.at(i);
        if (point.role == kind && point.pointId == pointId && point.signalId == signalId) {
            return true;
        }
    }
    return false;
}

bool checkPorts(const QVector<arp::front::PortConfig> &ports, qint64 timeoutMs)
{
    if (ports.size() != 2) {
        return fail("端口数量不是 2");
    }
    const arp::front::PortConfig *iec = portById(ports, 1);
    const arp::front::PortConfig *modbus = portById(ports, 2);
    if (iec == nullptr || modbus == nullptr) {
        return fail("找不到合成的 104 或 502 端口");
    }
    if (iec->kind != arp::front::PortKind::Iec104 || modbus->kind != arp::front::PortKind::ModbusTcp) {
        return fail("端口规约类型映射不对");
    }
    if (iec->port.net.PARANETPORT != 2404 || iec->binding.doubleNet != 1 || iec->binding.portA != 2404
        || iec->binding.portB != 2405 || iec->commonAddress != 7) {
        return fail("104 端口的网口或装置双网列不对");
    }
    if (iec->points.size() != 3 || !hasPoint(*iec, arp::protocol::RoleAnalog, 1003, 3001)
        || !hasPoint(*iec, arp::protocol::RoleDigital, 1001, 2001)
        || !hasPoint(*iec, arp::protocol::RoleDigital, 1002, 2002)) {
        return fail("104 端口的点映射不对（应按 POINTID 绑定）");
    }
    if (iec->controls.size() != 2 || iec->controls.at(0).ctrlSignalId != 7001
        || iec->controls.at(0).pointId != 2010 || iec->controls.at(1).pointId != 2011) {
        return fail("104 端口的遥控映射不对（应取 CLOSEPOINTID）");
    }
    if (modbus->binding.doubleNet != 0 || modbus->slaveAddress != 1) {
        return fail("502 端口的装置列不对");
    }
    if (modbus->points.size() != 2 || !hasPoint(*modbus, arp::protocol::RoleAnalog, 0, 5001)
        || !hasPoint(*modbus, arp::protocol::RoleDigital, 19, 4001)) {
        return fail("502 端口的点映射不对（应按 SEQINNODE 绑定）");
    }
    if (modbus->controls.size() != 1 || modbus->controls.at(0).ctrlSignalId != 7003
        || modbus->controls.at(0).pointId != 3) {
        return fail("502 端口的遥控映射不对（应取 CLOSESEQINNODE）");
    }
    if (iec->controlTimeoutMs != timeoutMs || modbus->controlTimeoutMs != timeoutMs) {
        return fail("遥控超时没有取自 SYSINFOTABLE.OPERTIMEOUT");
    }
    std::printf("ports=2 iec104_points=%d iec104_controls=%d modbus_points=%d modbus_controls=%d "
                "timeout_ms=%lld\n",
                iec->points.size(), iec->controls.size(), modbus->points.size(), modbus->controls.size(),
                static_cast<long long>(timeoutMs));
    return true;
}

// 本机 ini 来源的一个小用例：一个 104 端口段，带点和遥控，不走数据库。
bool checkIniCase(const QString &dir)
{
    const QString path = QDir(dir).filePath(QStringLiteral("front_ini_case.ini"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return fail("无法写入 ini 用例");
    }
    const QChar nl(QLatin1Char(10));
    QStringList lines;
    lines << QStringLiteral("[CFGCOMMPORT.1]") << QStringLiteral("PORTID=1")
          << QStringLiteral("PORTPROTOCOLID=104") << QStringLiteral("PORTTYPE=2")
          << QStringLiteral("PARANETPORT=2404") << QStringLiteral("PARANETADDR=ini-addr")
          << QStringLiteral("COMMONADDRESS=7") << QStringLiteral("YX.1001=2001")
          << QStringLiteral("YC.1003=3001") << QStringLiteral("YK.7001=2010");
    QTextStream out(&file);
    out.setCodec("UTF-8");
    out << lines.join(nl) << nl;
    file.close();

    arp::front::IniPortConfigSource source(path);
    QString error;
    QVector<arp::front::PortConfig> ports;
    if (!source.load(&ports, &error) || ports.size() != 1) {
        return fail("ini 用例装载失败");
    }
    const arp::front::PortConfig &port = ports.at(0);
    if (port.kind != arp::front::PortKind::Iec104 || port.points.size() != 2
        || port.controls.size() != 1 || port.controls.at(0).pointId != 2010 || port.commonAddress != 7) {
        return fail("ini 用例的端口、点或遥控不对");
    }
    return true;
}

// 规约参数先取库里端口的保留信息列，再由本机 front.ini 的同名键覆盖；保留信息里不认识的内容不影响装载。
bool checkResInfo(const QString &dbIni, const QString &dir)
{
    QString error;
    arp::db::Database db;
    if (!db.loadFromIni(dbIni, &error) || !db.open(&error)
        || !db.exec(QStringLiteral("UPDATE \"CFGCOMMPORT\" SET \"RESINFO\" = 'GIPERIOD=60;CP56TIMEBASE=LOCAL;现场备注' "
                                 "WHERE \"PORTID\" = 1"),
                  &error)) {
        return fail("无法写端口的保留信息");
    }
    db.close();
    const QString frontIni = QDir(dir).filePath(QStringLiteral("front_overlay.ini"));
    QFile file(frontIni);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return fail("无法写入本机 ini");
    }
    file.write("[CFGCOMMPORT.1]\nCP56TIMEBASE=UTC\n");
    file.close();
    arp::front::ConfigPortSource dbSource(dbIni);
    arp::front::LocalKeyOverlaySource overlay(dbSource, frontIni);
    QVector<arp::front::PortConfig> ports;
    if (!overlay.load(&ports, &error)) {
        return fail("带保留信息的端口装载失败");
    }
    const arp::front::PortConfig *iec = portById(ports, 1);
    if (iec == nullptr || iec->iec104.giPeriodSec != 60 || iec->iec104.cp56Local) {
        return fail("总召唤周期应取库里的 60 秒，时标基准应被本机 ini 改回 UTC");
    }
    std::printf("resinfo: GIPERIOD from the database, CP56TIMEBASE overridden by front.ini\n");
    return true;
}

bool runCheck(const QString &driverPath, const QString &schemaPath, const QString &fixturePath)
{
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        return fail("无法创建临时目录");
    }
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("front_config.db"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("front_config.ini"));
    if (!writeDbIni(iniPath, driverPath, dbPath)) {
        return fail("无法写入临时配置");
    }
    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(iniPath, &error) || !db.open(&error)) {
        std::fprintf(stderr, "%s: %s\n", kCheckName, error.toUtf8().constData());
        return false;
    }
    int statements = 0;
    if (!db.execScript(schemaPath, &statements, &error) || !db.execScript(fixturePath, &statements, &error)) {
        std::fprintf(stderr, "%s: %s\n", kCheckName, error.toUtf8().constData());
        return false;
    }

    // 超时用 SYSINFOTABLE 的 OPERTIMEOUT（夹具里是 7 秒，不是缺省的 15 秒）。
    arp::config::ConfigSnapshot snapshot;
    if (!arp::config::ConfigLoader().load(db, &snapshot, &error)) {
        std::fprintf(stderr, "%s: %s\n", kCheckName, error.toUtf8().constData());
        return false;
    }
    qint64 seconds = 0;
    if (!arp::config::operateTimeoutSeconds(snapshot, &seconds)) {
        return fail("夹具里没有 SYSINFOTABLE 行");
    }

    arp::front::ConfigPortSource source(iniPath);
    QVector<arp::front::PortConfig> ports;
    if (!source.load(&ports, &error)) {
        std::fprintf(stderr, "%s: %s\n", kCheckName, error.toUtf8().constData());
        return false;
    }
    if (!checkIniCase(tempDir.path())) {
        return false;
    }
    db.close();
    return checkPorts(ports, seconds * 1000) && checkResInfo(iniPath, tempDir.path());
}

}  // namespace

int main(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    arp::core::Cli cli("arp_front_config_check", "用法：arp_front_config_check [选项]");
    std::vector<std::string> args;
    const QStringList qtArgs = QCoreApplication::arguments();
    for (int i = 0; i < qtArgs.size(); ++i) {
        args.push_back(qtArgs.at(i).toStdString());
    }
    int exitCode = arp::core::kExitOk;
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    const bool ok = runCheck(QStringLiteral(ARP_FRONT_DB_DRIVER), QStringLiteral(ARP_FRONT_DB_SCHEMA),
                             QStringLiteral(ARP_FRONT_DB_FIXTURE));
    if (!ok) {
        return 1;
    }
    std::printf("PASS: front config source (ports, devices, points, controls, timeout)\n");
    return 0;
}
