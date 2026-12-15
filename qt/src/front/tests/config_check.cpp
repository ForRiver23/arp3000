// arp_front_config_check：前置端口配置来源自检。
// 在临时 SQLite 库上建库、装入前置合成夹具（tests/front_synthetic_fixture.sql，全部是合成数据），
// 经 ConfigPortSource 装载，核对两个端口的类型、装置双网列、点、遥控，以及遥控超时取自 SYSINFOTABLE。
// Modbus 应答超时与重发次数：库里装出的 Modbus TCP 端口取缺省 1000 毫秒、重发 3 次，RESINFO 的
// RESPONSETIMEOUT、RETRYCOUNT 覆盖缺省，本机 ini 再覆盖；ini 来源的 Modbus RTU 端口按波特率取缺省
// （用户 2026-11-23「修modebus」）。
// 用法：arp_front_config_check（路径由构建系统给）。全部通过返回 0。

#include "arp/front/config_port_source.h"
#include "arp/front/dispatch_convention.h"
#include "arp/front/dispatch_forward_config.h"
#include "arp/front/fep_bundle.h"
#include "arp/front/ini_port_source.h"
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
    if (modbus->timeout.ackTimeoutMs != 1000 || modbus->timeout.retryLimit != 3) {
        return fail("库里装出的 Modbus TCP 端口应答超时应缺省 1000 毫秒、重发 3 次");
    }
    if (iec->timeout.ackTimeoutMs != arp::protocol::TimeoutConfig().ackTimeoutMs) {
        return fail("IEC 104 端口的超时不应被 Modbus 缺省改动");
    }
    std::printf("ports=2 iec104_points=%d iec104_controls=%d modbus_points=%d modbus_controls=%d "
                "timeout_ms=%lld\n",
                iec->points.size(), iec->controls.size(), modbus->points.size(), modbus->controls.size(),
                static_cast<long long>(timeoutMs));
    return true;
}

// ini 来源的 Modbus 端口：RTU 9600 波特不写键时按波特率取缺省（约 503 毫秒，不少于 500）、重发 3 次；
// RTU 1200 波特约 2620 毫秒；TCP 写了 RESPONSETIMEOUT=800、RETRYCOUNT=1 的按键取值。
bool checkIniModbusTimeout(const QString &dir)
{
    const QString path = QDir(dir).filePath(QStringLiteral("front_ini_modbus.ini"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return fail("无法写入 Modbus ini 用例");
    }
    // Modbus RTU 的 PORTPROTOCOLID 只在 kProtocolIdModbusRtu 一处定义，这里照它写。
    const QString rtuId = QString::number(arp::front::kProtocolIdModbusRtu);
    const QString body = QStringLiteral("[CFGCOMMPORT.3]\nPORTID=3\nPORTPROTOCOLID=502\nPORTTYPE=6\n"
                                        "PARANETPORT=502\nPARANETADDR=ini-addr\nRESPONSETIMEOUT=800\n"
                                        "RETRYCOUNT=1\n"
                                        "[CFGCOMMPORT.4]\nPORTID=4\nPORTPROTOCOLID=%1\nPORTTYPE=2\n"
                                        "PARAASYNBAUD=9600\nDEVICENAME=ini-tty\n"
                                        "[CFGCOMMPORT.5]\nPORTID=5\nPORTPROTOCOLID=%1\nPORTTYPE=2\n"
                                        "PARAASYNBAUD=1200\nDEVICENAME=ini-tty\n")
                             .arg(rtuId);
    file.write(body.toUtf8());
    file.close();
    arp::front::IniPortSource source(path);
    QString error;
    QVector<arp::front::PortConfig> ports;
    if (!source.load(&ports, &error) || ports.size() != 3) {
        return fail("Modbus ini 用例装载失败");
    }
    const arp::front::PortConfig *tcp = portById(ports, 3);
    const arp::front::PortConfig *rtu = portById(ports, 4);
    const arp::front::PortConfig *slow = portById(ports, 5);
    if (tcp == nullptr || tcp->timeout.ackTimeoutMs != 800 || tcp->timeout.retryLimit != 1) {
        return fail("Modbus TCP 端口的 RESPONSETIMEOUT、RETRYCOUNT 没有生效");
    }
    if (rtu == nullptr || rtu->kind != arp::front::PortKind::ModbusRtu
        || rtu->timeout.ackTimeoutMs != arp::front::modbusRtuResponseTimeoutMs(9600)
        || rtu->timeout.ackTimeoutMs < 500 || rtu->timeout.ackTimeoutMs > 600
        || rtu->timeout.retryLimit != 3) {
        return fail("Modbus RTU 9600 波特的缺省应答超时应约 500 毫秒、重发 3 次");
    }
    if (slow == nullptr || slow->timeout.ackTimeoutMs < 2500 || slow->timeout.ackTimeoutMs > 2800) {
        return fail("Modbus RTU 1200 波特的缺省应答超时应按波特率放长（约 2620 毫秒）");
    }
    std::printf("modbus timeout: tcp ini 800 ms x1 retry, rtu 9600 baud %d ms x%d, rtu 1200 baud %d ms\n",
                rtu->timeout.ackTimeoutMs, rtu->timeout.retryLimit, slow->timeout.ackTimeoutMs);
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
          << QStringLiteral("PORTPROTOCOLID=104") << QStringLiteral("PORTTYPE=6")
          << QStringLiteral("PARANETPORT=2404") << QStringLiteral("PARANETADDR=ini-addr")
          << QStringLiteral("COMMONADDRESS=7") << QStringLiteral("YX.1001=2001")
          << QStringLiteral("YC.1003=3001") << QStringLiteral("YK.7001=2010");
    QTextStream out(&file);
    out.setCodec("UTF-8");
    out << lines.join(nl) << nl;
    file.close();

    arp::front::IniPortSource source(path);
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
    return checkIniModbusTimeout(dir);
}

// 规约参数先取库里端口的保留信息列，再由本机 front.ini 的同名键覆盖；保留信息里不认识的内容不影响装载。
bool checkResInfo(const QString &dbIni, const QString &dir)
{
    QString error;
    arp::db::Database db;
    if (!db.loadFromIni(dbIni, &error) || !db.open(&error)
        || !db.exec(QStringLiteral("UPDATE \"CFGCOMMPORT\" SET \"RESINFO\" = 'GIPERIOD=60;CP56TIMEBASE=LOCAL;现场备注' "
                                 "WHERE \"PORTID\" = 1"),
                  &error)
        || !db.exec(QStringLiteral("UPDATE \"CFGCOMMPORT\" SET \"RESINFO\" = 'RESPONSETIMEOUT=1500;RETRYCOUNT=2' "
                                 "WHERE \"PORTID\" = 2"),
                  &error)) {
        return fail("无法写端口的保留信息");
    }
    db.close();
    const QString frontIni = QDir(dir).filePath(QStringLiteral("front_overlay.ini"));
    QFile file(frontIni);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return fail("无法写入本机 ini");
    }
    file.write("[CFGCOMMPORT.1]\nCP56TIMEBASE=UTC\n[CFGCOMMPORT.2]\nRETRYCOUNT=0\n");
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
    const arp::front::PortConfig *modbus = portById(ports, 2);
    if (modbus == nullptr || modbus->timeout.ackTimeoutMs != 1500 || modbus->timeout.retryLimit != 0) {
        return fail("Modbus 应答超时应取库里 RESINFO 的 1500 毫秒，重发次数应被本机 ini 改成 0");
    }
    std::printf("resinfo: GIPERIOD from the database, CP56TIMEBASE overridden by front.ini; "
                "modbus RESPONSETIMEOUT 1500 ms from the database, RETRYCOUNT 0 from front.ini\n");
    return true;
}

// 同一端口挂多台 RTUNITINFO（例如 RS485 总线挂多个从站）以及遥控 TRIP/STOP 独立点号装载。
bool checkMultiUnitPort(const QString &dbIni)
{
    QString error;
    arp::db::Database db;
    if (!db.loadFromIni(dbIni, &error) || !db.open(&error)) {
        return fail("多装置测试打开临时库失败");
    }
    const char *const sql[] = {
        "INSERT INTO \"RTUNITINFO\" (\"UNITID\", \"UNITNAME\", \"SITEID\", \"UNITMODELID\", "
        "\"UNITOPERPROP\", \"RETURNTYPE\", \"PORTLOGICID\", \"DOUBLENET\", \"COMMADDR\") "
        "VALUES (3, '合成从站9', 1, 1, 0, 0, 102, 0, 9)",
        "INSERT INTO \"RTANALOG\" (\"YCSIGNALID\", \"YCSIGNALNAME\", \"SITEID\", \"BAYID\", "
        "\"PROPERTY\", \"SIGNALGRADE\", \"TYPE\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", "
        "\"POINTID\", \"ALARMAVAILBLE\", \"ALARMTOP\", \"ALARMTOPDEATH\", \"ALARMBOTTOM\", "
        "\"ALARMBOTTOMDEATH\", \"ALARMGRADE\", \"ALARMHITOP\", \"ALARMHITOPDEATH\", "
        "\"ALARMLOWBOTTOM\", \"ALARMLOWBOTTOMDEATH\", \"ALARMCHANGEVALUE\", \"PTORCT\", "
        "\"TIMESPARA\", \"ADDPARA\", \"SIGUNITNAMEID\", \"SENSITY\", \"CALCID\", \"STOREMODE\", "
        "\"LINKCTRLID\", \"SCALE\", \"SCOPE\", \"YCMAXVALUE\", \"REALVALUE\", \"SEQINNODE\") "
        "VALUES (5009, '从站9遥测', 1, 1, 0, 0, 0, 1, 3, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
        "0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0.0, 2)",
        "INSERT INTO \"RTCONTROL\" (\"CTRLSIGNALID\", \"CTRLSIGNALNAME\", \"SITEID\", \"BAYID\", "
        "\"EQUIPID\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", \"CLOSEPOINTID\", "
        "\"TRIPPOINTID\", \"STOPPOINTID\", \"CONTROLTYPE\", \"CONDITIONEXPID\", "
        "\"CLOSESEQINNODE\", \"TRIPSEQINNODE\", \"STOPSEQINNODE\", \"NEEDCHECKSTATE\", "
        "\"NEEDWFCHECK\", \"YKALLOWSTOP\") VALUES (7009, '从站9遥控', 1, 1, 1, 1, 3, 1, 0, 0, 0, "
        "2, 0, 10, 11, 12, 0, 0, 1)"
    };
    for (std::size_t i = 0; i < sizeof(sql) / sizeof(sql[0]); ++i) {
        if (!db.exec(QString::fromUtf8(sql[i]), &error)) {
            return fail("多装置测试写入第二台装置失败");
        }
    }
    db.close();
    arp::front::ConfigPortSource source(dbIni);
    QVector<arp::front::PortConfig> ports;
    if (!source.load(&ports, &error)) {
        return fail("多装置测试装载端口失败");
    }
    const arp::front::PortConfig *modbus = portById(ports, 2);
    if (modbus == nullptr || modbus->points.size() != 3 || modbus->controls.size() != 2) {
        return fail("同一端口挂两台装置时应装载全部装置的点和遥控");
    }
    bool foundSlave9Point = false;
    for (int i = 0; i < modbus->points.size(); ++i) {
        const arp::front::PointBinding &p = modbus->points.at(i);
        if (p.signalId == 5009 && p.deviceAddress == 9 && p.pointId == 2) {
            foundSlave9Point = true;
        }
    }
    bool foundSlave9Ctrl = false;
    for (int i = 0; i < modbus->controls.size(); ++i) {
        const arp::front::ControlBinding &c = modbus->controls.at(i);
        if (c.ctrlSignalId == 7009 && c.deviceAddress == 9 && c.pointIdForOper(1) == 10
            && c.pointIdForOper(0) == 11 && c.pointIdForOper(2) == 12) {
            foundSlave9Ctrl = true;
        }
    }
    if (!foundSlave9Point || !foundSlave9Ctrl) {
        return fail("第二台装置的 COMMADDR 或 CLOSE/TRIP/STOP 点号绑定不对");
    }
    std::printf("multi-unit: port 2 loaded both slave 1 and slave 9 with close/trip/stop IDs\n");

    // COMM-11 / COMM-15 / COMM-14 / COMM-17 / SEAM-03 回归核对：
    // 1) SEAM-03: ConfigPortSource::watchedTables / wfOnlyTables 完整覆盖五防与厂站/挂牌/设备闭锁表。
    {
        arp::front::ConfigPortSource watchSrc(dbIni);
        const QStringList wfTables = watchSrc.wfOnlyTables();
        const QStringList allTables = watchSrc.watchedTables();
        const char *const kRequiredWf[] = {
            "CFGSITE", "SIGNDATA", "CFGWFTICKETTEMPLATEPARA", "WFSIGMAP", "CFGWFEQUIPLOCK",
            "STDWFLOCKTYPE", "CFGWFKEYCOMMPARAM", "WFDEFAULTOPERTERM", "WFEQUIPOPERTERM",
            "WFEQUIPLOCK"
        };
        for (std::size_t i = 0; i < sizeof(kRequiredWf) / sizeof(kRequiredWf[0]); ++i) {
            const QString t = QString::fromLatin1(kRequiredWf[i]);
            if (!wfTables.contains(t) || !allTables.contains(t)) {
                return fail("SEAM-03: ConfigPortSource 缺少五防/配置监控表订阅");
            }
        }
    }

    // 2) COMM-11: LocalKeyOverlaySource 正确叠加串口 DEVICENAME / DEVICENAMEB。
    {
        QTemporaryDir overlayDir;
        if (!overlayDir.isValid()) {
            return fail("COMM-11: 创建临时目录失败");
        }
        const QString frontIni = QDir(overlayDir.path()).filePath(QStringLiteral("overlay.ini"));
        QFile f(frontIni);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return fail("COMM-11: 写入 overlay.ini 失败");
        }
        QTextStream ts(&f);
        ts.setCodec("UTF-8");
        ts << "[CFGCOMMPORT.2]\nDEVICENAME=COM11\nDEVICENAMEB=COM12\n";
        f.close();

        arp::front::ConfigPortSource baseSrc(dbIni);
        arp::front::LocalKeyOverlaySource overlay(baseSrc, frontIni);
        QVector<arp::front::PortConfig> overlaidPorts;
        if (!overlay.load(&overlaidPorts, &error)) {
            return fail("COMM-11: LocalKeyOverlaySource 装载失败");
        }
        const arp::front::PortConfig *p2 = portById(overlaidPorts, 2);
        if (p2 == nullptr || p2->deviceName != QStringLiteral("COM11")
            || p2->deviceNameB != QStringLiteral("COM12")) {
            return fail("COMM-11: LocalKeyOverlaySource 未叠加 DEVICENAME/DEVICENAMEB");
        }
    }

    // 3) COMM-15: 多装置端口第 2 台装置（UNITID=3）的状态遥信（AYXID=4909）必须进入 FepBundle 导出点表与 ownedDigitalIds。
    {
        if (!db.open(&error)) {
            return fail("COMM-15: 重新打开临时库失败");
        }
        const char *const extraYxSql[] = {
            "INSERT INTO \"RTDIGITAL\" (\"YXSIGNALID\", \"YXSIGNALNAME\", \"SITEID\", \"BAYID\", "
            "\"EQUIPID\", \"PROPERTY\", \"TYPE\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", "
            "\"POINTTYPE\", \"POINTID\", \"ALARMFLAGOPEN\", \"ALARMFLAGCLOSE\", \"CALCID\", "
            "\"ALWAYSONOFF\", \"OPENALWAYSONOFF\", \"CLOSEALWAYSONOFF\", \"SEQINNODE\") "
            "VALUES (4909, '从站9A网状态', 1, 1, 1, 0, 0, 1, 3, 1, 0, 0, 0, 0, 0, 0, 0, 0, 99)",
            "UPDATE \"RTUNITINFO\" SET \"AYXID\" = 4909 WHERE \"UNITID\" = 3"
        };
        for (std::size_t i = 0; i < sizeof(extraYxSql) / sizeof(extraYxSql[0]); ++i) {
            if (!db.exec(QString::fromUtf8(extraYxSql[i]), &error)) {
                return fail("COMM-15: 写入第二台装置状态遥信失败");
            }
        }
        db.close();

        arp::front::FepBundle bundle;
        if (!arp::front::FepBundle::exportFromDatabase(
                dbIni, 1, QStringLiteral("check"), QStringLiteral("comm15"), &bundle, &error)) {
            return fail("COMM-15: FepBundle::exportFromDatabase 失败");
        }
        const std::vector<std::int64_t> ownedYx = bundle.ownedDigitalIds();
        bool inOwned = false;
        for (std::size_t i = 0; i < ownedYx.size(); ++i) {
            if (ownedYx[i] == 4909) {
                inOwned = true;
            }
        }
        bool inCatalog = false;
        for (int i = 0; i < bundle.catalog.digitals.size(); ++i) {
            if (bundle.catalog.digitals.at(i).signalId == 4909) {
                inCatalog = true;
            }
        }
        if (!inOwned || !inCatalog) {
            return fail("COMM-15: FepBundle 未遍历 extraBindings 收集多装置状态遥信");
        }
    }

    // 4) COMM-14 & COMM-17: 4 段双网 NETPORTPARAM 完整解析 A/B 网主站 IP，非法白名单 fail-closed，
    //    以及监控口 CFGCOMMPORT.RESINFO 的 7 项 104 转发参数在 hostConfigOf 中真实生效。
    {
        arp::front::HostNetParam dualOne;
        if (!arp::front::parseHostNetPortParam(
                QStringLiteral("1,2404,192.0.2.10,198.51.100.10"), &dualOne, true)
            || dualOne.allowedIps.size() != 2
            || !dualOne.allowedIps.contains(QStringLiteral("192.0.2.10"))
            || !dualOne.allowedIps.contains(QStringLiteral("198.51.100.10"))) {
            return fail("COMM-14: n=1 的 4 段双网 NETPORTPARAM 未同时保留 A/B 网主站 IP");
        }

        if (!db.open(&error)) {
            return fail("COMM-17: 打开临时库失败");
        }
        const char *const fwdSql[] = {
            "INSERT INTO \"CFGCOMMPORT\" (\"PORTID\", \"PORTNAME\", \"NODEALIAID\", \"SECTID\", "
            "\"PORTINSECTID\", \"PORTTYPE\", \"PORTUSAGE\", \"PORTPROTOCOLID\", \"PORTLOGICID\", "
            "\"IFOPENED\", \"PARANETPORT\", \"RESINFO\") VALUES (15, '监控口15', 1, 0, 5, 6, 0, "
            "104, 115, 1, 2404, "
            "'COMMONADDRESS=9;SBFLAG=0;REQUIRESWITCHSBO=1;YXADDRBASE=100;YCADDRBASE=200;"
            "YMADDRBASE=300;YKADDRBASE=400')",
            "INSERT INTO \"CFGDIAODU\" (\"DIAODUID\", \"SITEID\", \"NODEALIAID\", \"DDNO\") "
            "VALUES (1, 1, 1, 1)",
            "INSERT INTO \"CFGDIAODUSIG\" (\"ID\", \"SITEID\", \"NODEALIAID\", \"DDNO\", "
            "\"DDSEQID\", \"SIGTYPE\", \"UNITID\", \"CHANNELID\", \"VALIDFLAG\") VALUES "
            "(1, 1, 1, 1, 1, 1, 2, 0, 1)",
            "INSERT INTO \"CFGHOST\" (\"ID\", \"SITEID\", \"NODEALIAID\", \"HOSTNO\", \"ISUSED\", "
            "\"DDNO\", \"SECTID\", \"MASTERPORTINSECTID\", \"NETPORTPARAM\") VALUES "
            "(1, 1, 1, 1, 1, 1, 0, 5, '1,2404,invalid_master_ip')"
        };
        for (std::size_t i = 0; i < sizeof(fwdSql) / sizeof(fwdSql[0]); ++i) {
            if (!db.exec(QString::fromUtf8(fwdSql[i]), &error)) {
                return fail("COMM-17: 写入监控口转发测试数据失败");
            }
        }
        arp::config::ConfigSnapshot snap;
        if (!arp::config::ConfigLoader().load(db, &snap, &error)) {
            return fail("COMM-17: ConfigLoader 失败");
        }
        db.close();

        QSet<qint64> dispPortIds;
        const QVector<arp::front::PortConfig> fwds =
            arp::front::dispatchForwardsOf(snap, 5000, &dispPortIds);
        if (fwds.size() != 1) {
            return fail("COMM-17: 未装配出测试 CFGHOST 通道");
        }
        const arp::front::PortConfig &fc = fwds.first();
        if (fc.commonAddress != 9 || fc.forwardSubstituted || !fc.forwardRequireSwitchSbo
            || fc.yxAddrBase != 100 || fc.ycAddrBase != 200 || fc.ymAddrBase != 300
            || fc.ykAddrBase != 400 || fc.points.isEmpty() || fc.points.first().pointId != 201) {
            return fail("COMM-17: 监控口 CFGCOMMPORT.RESINFO 的 7 项转发参数未生效");
        }
        if (!fc.restrictMasterIps || !fc.allowedMasterIps.isEmpty()) {
            return fail("COMM-14: 非空 NETPORTPARAM 全为非法 IP 时未置 restrictMasterIps fail-closed");
        }
    }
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
    return checkPorts(ports, seconds * 1000) && checkResInfo(iniPath, tempDir.path())
           && checkMultiUnitPort(iniPath);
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
