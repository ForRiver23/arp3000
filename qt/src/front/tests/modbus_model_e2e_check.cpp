// arp_front_modbus_model_check：前置 Modbus 保留参数全类型解析与下行控制端到端自检（ctest front_modbus_model）。
//
// 核对闭环：
//   1. SQLite 库经 ConfigPortSource 装载 CFGUNITMODEL(RES+RESINFO) 模板规则与 RTUNITINFO(RESINFO) 装置级覆盖规则，
//      多装置节点内 SEQINNODE 递增时按装置内点号 POINTID / CLOSEPOINTID 精确绑定；
//   2. ModbusTcpPortChannel 轮询解码 F32(CDAB)、F64(DCBA)、BCD(含非法半字节置 IV)、X16 混合符号、
//      A@stride 位段拆分、FC03 寄存器位域/高字节遥信、FC04 U64 遥脉，以及自动周期 FC16 校时；
//   3. 下行控制覆盖 YK(FC06 自定义合分控制字+偏移)、YKB(FC03->FC06 位域读改写，不破坏同寄存器其余位)、
//      YT(FC16 F32 CDAB + 关联遥测反工程量系数换算)、YTB(FC03->FC06 无符号位段设点及超上限拒绝)；
//   4. ModbusRtuPortChannel 跨寄存器位域 YKB(14|4) 经 FC03 读 2 寄存器 + FC16 写回 2 寄存器闭环通过。

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/front/config_port_source.h"
#include "arp/front/ini_port_config_source.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/modbus_rtu_port_channel.h"
#include "arp/front/modbus_tcp_port_channel.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/modbus_rtu_session.h"
#include "arp/protocol/modbus_tcp_session.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDate>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QHash>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTextStream>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>

namespace {

using namespace arp::front;
using namespace arp::protocol;

const char kProgram[] = "arp_front_modbus_model_check";
int gFails = 0;

void check(bool ok, const char* expr, int line)
{
    if (!ok) {
        ++gFails;
        std::fprintf(stderr, "%s:%d: 失败: %s\n", kProgram, line, expr);
    }
}

#define CHECK(cond) check((cond), #cond, __LINE__)

bool nearEq(double a, double b, double eps = 1e-4)
{
    return std::fabs(a - b) <= eps;
}

bool pumpUntil(const std::function<bool()>& done, int timeoutMs = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return true;
}

// 进程内多从站 64K 地址空间仿真总线（同时支持 Modbus TCP 与 Modbus RTU）。
class SimModbusBus {
public:
    quint16 holdingAt(quint8 slave, quint16 addr) const
    {
        return m_holding.value((static_cast<quint32>(slave) << 16) | addr, 0);
    }

    void setHolding(quint8 slave, quint16 addr, quint16 val)
    {
        m_holding.insert((static_cast<quint32>(slave) << 16) | addr, val);
    }

    void setInput(quint8 slave, quint16 addr, quint16 val)
    {
        m_input.insert((static_cast<quint32>(slave) << 16) | addr, val);
    }

    void replyTcp(const QByteArray& frame, QByteArray* out)
    {
        ModbusMessage req;
        if (ModbusTcpSession::decodeFrame(frame, false, -1, &req) != SessionOk) {
            return;
        }
        ModbusMessage resp = handleRequest(req);
        ModbusTcpSession::encodeResponse(resp, req.transactionId, out);
    }

    void replyRtu(const QByteArray& frame, QByteArray* out)
    {
        ModbusMessage req;
        if (ModbusRtuSession::decodeFrame(frame, false, -1, &req) != SessionOk) {
            return;
        }
        ModbusMessage resp = handleRequest(req);
        ModbusRtuSession::encodeResponse(resp, out);
    }

private:
    ModbusMessage handleRequest(const ModbusMessage& req)
    {
        ModbusMessage resp;
        resp.isResponse = true;
        resp.slaveAddress = req.slaveAddress;
        resp.function = req.function;
        resp.channel = req.channel;
        resp.quantity = req.quantity;
        if (req.function == ModbusReadHoldingRegisters || req.function == ModbusReadInputRegisters) {
            const QHash<quint32, quint16>& map =
                req.function == ModbusReadHoldingRegisters ? m_holding : m_input;
            for (quint16 i = 0; i < req.quantity; ++i) {
                const quint16 addr = static_cast<quint16>(req.channel + i);
                resp.registers.append(
                    map.value((static_cast<quint32>(req.slaveAddress) << 16) | addr, 0));
            }
        } else if (req.function == ModbusWriteSingleRegister && !req.registers.isEmpty()) {
            setHolding(req.slaveAddress, req.channel, req.registers.at(0));
            resp.registers = req.registers;
            resp.quantity = 1;
        } else if (req.function == ModbusWriteMultipleRegisters) {
            for (int i = 0; i < req.registers.size(); ++i) {
                setHolding(req.slaveAddress, static_cast<quint16>(req.channel + i),
                           req.registers.at(i));
            }
        } else if (req.function == ModbusWriteSingleCoil && !req.coils.isEmpty()) {
            resp.coils = req.coils;
            resp.quantity = 1;
        }
        return resp;
    }

    QHash<quint32, quint16> m_holding;
    QHash<quint32, quint16> m_input;
};

bool buildTestSqliteIni(const QTemporaryDir& tempDir, QString* outIniPath, QString* err)
{
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("modbus_model_test.sqlite"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("db.ini"));
    {
        QFile ini(iniPath);
        if (!ini.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            *err = QStringLiteral("无法写 db.ini");
            return false;
        }
        QString text;
        text += QStringLiteral("driver=sqlite\n");
        text += QStringLiteral("library=") + QString::fromUtf8(ARP_FRONT_DB_DRIVER) + QLatin1Char('\n');
        text += QStringLiteral("host=\nport=0\n");
        text += QStringLiteral("database=") + dbPath + QLatin1Char('\n');
        text += QStringLiteral("user=\n");
        ini.write(text.toUtf8());
    }
    arp::db::Database db;
    if (!db.loadFromIni(iniPath, err) || !db.open(err)) {
        return false;
    }
    int stmts = 0;
    if (!db.execScript(QString::fromUtf8(ARP_FRONT_DB_SCHEMA), &stmts, err)) {
        return false;
    }

    const QString tplRes = QStringLiteral(
        "YC=03,0000,4,1,2,3,0,0;"
        "YC=03,0010,4,3,7,1,0,0;"
        "YC=03,0020,2,4,8,0,0,0;"
        "YC=03,0030,2,6,5,0,2,0;"
        "YC=03,0040,2,8,A@16|0:4|4:4,0,0,0;"
        "YX=03,0100,1,1,4,0,0;"
        "YX=03,0101,1,17,2,0,0");
    const QString tplResInfo = QStringLiteral(
        "YM=04,0200,4,1,9,0,0,0;"
        "YK=06,0300,1,1,AA5500AA,00010002;"
        "YKB=06,0310,4|3,2,00050002;"
        "YT=10,0320,2,1,1,3;"
        "YTB=06,0330,A|8:4,2,0,A;"
        "校时=0400,6,YMDhms");

    const QStringList inserts = {
        QStringLiteral("INSERT INTO CFGSITE (SITEID, SITENAME, SITETYPE) VALUES (1, '测试站', 1)"),
        QStringLiteral("INSERT INTO CFGBAY (BAYID, BAYNAME, SITEID, ABNORMALFLASHFLAG) VALUES (1, '间隔1', 1, 0)"),
        QStringLiteral(
            "INSERT INTO CFGCOMMPORT (PORTID, PORTLOGICID, PORTNAME, SITEID, NODEALIAID, SECTID, "
            "PORTINSECTID, PORTTYPE, PORTPROTOCOLID, PORTUSAGE, IFOPENED, POLLINGINTV, "
            "PARANETPORT, PARANETADDR, RESINFO) "
            "VALUES (101, 101, 'MBTCP1', 1, 1, 1, 1, 6, 502, 1, 1, 30, 502, '合成地址M', "
            "'CSPERIOD=1;FRAMEINTV=1')"),
        QStringLiteral(
            "INSERT INTO CFGUNITMODEL (UNITMODELID, UNITMODELNAME, BHEVENTTERMINALSTART, "
            "BHSELFTERMINALSTART, UNITTYPE, SUPPORTOPERPROP, VIRTUALFLAG, COMPANYNAME, RES, RESINFO) "
            "VALUES (10, 'PCS模板', 0, 0, 1, 1, 0, '厂商A', '%1', '%2')")
            .arg(tplRes, tplResInfo),
        // 装置 1：继承模板规则
        QStringLiteral(
            "INSERT INTO RTUNITINFO (UNITID, UNITNAME, SITEID, BAYID, NODEALIAID, PORTLOGICID, "
            "SECTID, MAINPORTINSECTID, COMMADDR, UNITMODELID, UNITOPERPROP, RETURNTYPE, POWERON) "
            "VALUES (1, '1号变流器', 1, 1, 1, 101, 1, 1, 1, 10, 1, 0, 1)"),
        // 装置 2：用自身 RESINFO 覆盖模板规则（I32 BADC），且 SEQINNODE 从 50 起递增，POINTID 仍为 1
        QStringLiteral(
            "INSERT INTO RTUNITINFO (UNITID, UNITNAME, SITEID, BAYID, NODEALIAID, PORTLOGICID, "
            "SECTID, MAINPORTINSECTID, COMMADDR, UNITMODELID, UNITOPERPROP, RETURNTYPE, POWERON, RESINFO) "
            "VALUES (2, '2号变流器', 1, 1, 1, 101, 1, 1, 2, 10, 1, 0, 1, 'YC=03,0500,2,1,4,2,0,0')")
    };
    for (int i = 0; i < inserts.size(); ++i) {
        if (!db.exec(inserts.at(i), err)) {
            return false;
        }
    }

    // 装置 1 遥测点 1..11（SEQINNODE 故意设为 101..111，检验 POINTID 优先绑定）
    for (int p = 1; p <= 11; ++p) {
        const qint64 linkCtrl = (p == 1) ? 8003 : 0;
        const double timesPara = (p == 1) ? 0.1 : 0.0;
        const QString sql = QStringLiteral(
            "INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, PROPERTY, SIGNALGRADE, "
            "TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, SEQINNODE, ALARMAVAILBLE, "
            "ALARMTOP, ALARMTOPDEATH, ALARMBOTTOM, ALARMBOTTOMDEATH, ALARMGRADE, "
            "ALARMHITOP, ALARMHITOPDEATH, ALARMLOWBOTTOM, ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, "
            "PTORCT, TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, CALCID, STOREMODE, "
            "LINKCTRLID, SCALE, SCOPE, YCMAXVALUE) "
            "VALUES (%1, 'YC_%2', 1, 1, 0, 0, 0, 1, 1, 10, %2, %3, 0, "
            "0,0,0,0,0,0,0,0,0,0, 0, %4, 0, 0, 0, 0, 0, %5, 0, 0, 0)")
                                .arg(1000 + p)
                                .arg(p)
                                .arg(100 + p)
                                .arg(timesPara)
                                .arg(linkCtrl);
        if (!db.exec(sql, err)) {
            return false;
        }
    }
    // 装置 2 遥测点 POINTID=1, SEQINNODE=201 -> YCSIGNALID=2001
    {
        const QString sql = QStringLiteral(
            "INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, PROPERTY, SIGNALGRADE, "
            "TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, SEQINNODE, ALARMAVAILBLE, "
            "ALARMTOP, ALARMTOPDEATH, ALARMBOTTOM, ALARMBOTTOMDEATH, ALARMGRADE, "
            "ALARMHITOP, ALARMHITOPDEATH, ALARMLOWBOTTOM, ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, "
            "PTORCT, TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, CALCID, STOREMODE, "
            "LINKCTRLID, SCALE, SCOPE, YCMAXVALUE) "
            "VALUES (2001, 'U2_YC1', 1, 1, 0, 0, 0, 1, 2, 10, 1, 201, 0, "
            "0,0,0,0,0,0,0,0,0,0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)");
        if (!db.exec(sql, err)) {
            return false;
        }
    }

    // 装置 1 遥信点：映射 POINTID=1, 5, 17（其余未映射槽位检验稀疏容错）
    const int yxPoints[3] = {1, 5, 17};
    for (int i = 0; i < 3; ++i) {
        const int p = yxPoints[i];
        const QString sql = QStringLiteral(
            "INSERT INTO RTDIGITAL (YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, EQUIPID, PROPERTY, "
            "TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, POINTID, SEQINNODE, "
            "ALARMFLAGOPEN, ALARMFLAGCLOSE, CALCID, ALWAYSONOFF, OPENALWAYSONOFF, CLOSEALWAYSONOFF) "
            "VALUES (%1, 'YX_%2', 1, 1, 1, 0, 0, 1, 1, 10, 0, %2, %3, 0, 0, 0, 0, 0, 0)")
                                .arg(3000 + p)
                                .arg(p)
                                .arg(300 + p);
        if (!db.exec(sql, err)) {
            return false;
        }
    }

    // 装置 1 遥脉点 POINTID=1 -> YMSIGNALID=4001
    {
        const QString sql = QStringLiteral(
            "INSERT INTO RTPOWER (YMSIGNALID, YMSIGNALNAME, SITEID, BAYID, EQUIPID, NODEALIAID, "
            "UNITID, UNITMODELID, POINTID, SEQINNODE, PROPERTY, TYPE, INITVALUE, MAXVALUE, "
            "PTORCT, TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, STOREMODE, SCALE) "
            "VALUES (4001, 'YM_1', 1, 1, 1, 1, 1, 10, 1, 401, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)");
        if (!db.exec(sql, err)) {
            return false;
        }
    }

    // 装置 1 遥控/遥调：
    // 8001 -> YK #1 (SinglePoint, CLOSEPOINTID=1)
    // 8002 -> YKB #2 (SinglePoint, CLOSEPOINTID=2)
    // 8003 -> YT #1 (SetpointFloat, CLOSEPOINTID=1，与 YK #1 同序号但按控制类型自动区分！)
    // 8004 -> YTB #2 (ModbusRegister, CLOSEPOINTID=2，与 YKB #2 同序号但按控制类型自动区分！)
    const QStringList ctrlSqls = {
        QStringLiteral("INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, "
                       "NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, "
                       "CONTROLTYPE, OPERTYPE, CONDITIONEXPID, CLOSESEQINNODE, TRIPSEQINNODE, "
                       "NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP) "
                       "VALUES (8001, 'YK_1', 1, 1, 1, 1, 1, 10, 1, 1, 0, 0, 1, 0, 501, 501, 0, 0, 0)"),
        QStringLiteral("INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, "
                       "NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, "
                       "CONTROLTYPE, OPERTYPE, CONDITIONEXPID, CLOSESEQINNODE, TRIPSEQINNODE, "
                       "NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP) "
                       "VALUES (8002, 'YKB_2', 1, 1, 1, 1, 1, 10, 2, 2, 0, 0, 1, 0, 502, 502, 0, 0, 0)"),
        QStringLiteral("INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, "
                       "NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, "
                       "CONTROLTYPE, OPERTYPE, CONDITIONEXPID, CLOSESEQINNODE, TRIPSEQINNODE, "
                       "NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP) "
                       "VALUES (8003, 'YT_1', 1, 1, 1, 1, 1, 10, 1, 1, 0, 6, 1, 0, 503, 503, 0, 0, 0)"),
        QStringLiteral("INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, "
                       "NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, "
                       "CONTROLTYPE, OPERTYPE, CONDITIONEXPID, CLOSESEQINNODE, TRIPSEQINNODE, "
                       "NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP) "
                       "VALUES (8004, 'YTB_2', 1, 1, 1, 1, 1, 10, 2, 2, 0, 3, 1, 0, 504, 504, 0, 0, 0)")
    };
    for (int i = 0; i < ctrlSqls.size(); ++i) {
        if (!db.exec(ctrlSqls.at(i), err)) {
            return false;
        }
    }

    *outIniPath = iniPath;
    return true;
}

void populateSimBusData(SimModbusBus* bus)
{
    // 1. YC 0x0000..0x0003: F32 CDAB:
    //    Pt1 raw = 250.0f (0x437A0000 -> CDAB: reg0=0x0000, reg1=0x437A), TIMESPARA=0.1 => 25.0
    //    Pt2 raw = -12.5f (0xC1480000 -> CDAB: reg2=0x0000, reg3=0xC148) => -12.5
    bus->setHolding(1, 0x0000, 0x0000);
    bus->setHolding(1, 0x0001, 0x437A);
    bus->setHolding(1, 0x0002, 0x0000);
    bus->setHolding(1, 0x0003, 0xC148);

    // 2. YC 0x0010..0x0013: F64 DCBA = 1234.5625 (IEEE754 = 0x40934A4000000000)
    //    DCBA(完全字节反序): bytes 00 00 00 00 40 4A 93 40 -> reg0=0x0000, reg1=0x0000, reg2=0x404A, reg3=0x9340
    bus->setHolding(1, 0x0010, 0x0000);
    bus->setHolding(1, 0x0011, 0x0000);
    bus->setHolding(1, 0x0012, 0x404A);
    bus->setHolding(1, 0x0013, 0x9340);

    // 3. YC 0x0020..0x0021: BCD: 0x4925 -> 4925, 0x12FA -> 非法半字节置 IV
    bus->setHolding(1, 0x0020, 0x4925);
    bus->setHolding(1, 0x0021, 0x12FA);

    // 4. YC 0x0030..0x0031: X16 signParam=0x2: 0xFFFA -> Pt6 无符号 65530, Pt7 有符号 -6
    bus->setHolding(1, 0x0030, 0xFFFA);
    bus->setHolding(1, 0x0031, 0xFFFA);

    // 5. YC 0x0040..0x0041: A@1|0:4|4:4: reg0=0x00A3 (low=3, high=10), reg1=0x007C (low=12, high=7)
    bus->setHolding(1, 0x0040, 0x00A3);
    bus->setHolding(1, 0x0041, 0x007C);

    // 6. YX 0x0100: BitField = 0x0011 (bit0=1 -> Pt1=1, bit4=1 -> Pt5=1); 0x0101: HighByte = 0x2B99 -> Pt17=0x2B(43)
    bus->setHolding(1, 0x0100, 0x0011);
    bus->setHolding(1, 0x0101, 0x2B99);

    // 7. YM 0x0200..0x0203 (FC04 Input): U64 ABCD = 0x0000000100000005 = 4294967301
    bus->setInput(1, 0x0200, 0x0000);
    bus->setInput(1, 0x0201, 0x0001);
    bus->setInput(1, 0x0202, 0x0000);
    bus->setInput(1, 0x0203, 0x0005);

    // 8. 预填被 RMW 修改的保持寄存器初始背景位，验证不破坏相邻位：
    bus->setHolding(1, 0x0310, 0xA509);  // bit4..6 初始为 0，其余位为 1010_0101_0000_1001
    bus->setHolding(1, 0x0330, 0xF05A);  // bit8..11 初始为 0，高4位 F，低8位 5A

    // 9. 装置 2 (slave=2) 0x0500..0x0501: I32 BADC: -100000 = 0xFFFE7960 -> BADC: reg0=0xFEFF, reg1=0x6079
    bus->setHolding(2, 0x0500, 0xFEFF);
    bus->setHolding(2, 0x0501, 0x6079);
}

void runE2eChecks()
{
    QTemporaryDir tempDir;
    CHECK(tempDir.isValid());
    QString iniPath;
    QString err;
    CHECK(buildTestSqliteIni(tempDir, &iniPath, &err));
    if (gFails > 0) {
        std::fprintf(stderr, "SQLite 夹具错误: %s\n", err.toUtf8().constData());
        return;
    }

    ConfigPortSource source(iniPath);
    QVector<PortConfig> ports;
    CHECK(source.load(&ports, &err));
    CHECK(ports.size() == 1);
    if (ports.isEmpty()) {
        return;
    }
    const PortConfig& cfg = ports.at(0);
    CHECK(cfg.modbusUnits.size() == 2);
    CHECK(cfg.controls.size() == 4);

    arp::rtdb::RtdbMng& rtdb = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 64;
    cap.digitalPoints = 64;
    cap.powerPoints = 16;
    cap.ycQueue = 256;
    cap.yxQueue = 256;
    cap.ymQueue = 64;
    cap.commandQueue = 64;
    cap.controlResultQueue = 64;
    CHECK(rtdb.open(cap) == arp::rtdb::kOk);

    SimModbusBus bus;
    populateSimBusData(&bus);

    MemoryByteTransport tcpSideA;
    MemoryByteTransport tcpSideB;
    MemoryByteTransport::pair(&tcpSideA, &tcpSideB);
    QObject::connect(&tcpSideB, &ByteTransport::bytesReceived, [&](const QByteArray& bytes) {
        QByteArray reply;
        bus.replyTcp(bytes, &reply);
        if (!reply.isEmpty()) {
            tcpSideB.write(reply);
        }
    });

    RtdbSink sink(&rtdb);
    ModbusTcpPortChannel tcpChannel(cfg, &sink);
    tcpChannel.setTransports(&tcpSideA, nullptr);
    tcpSideA.open();
    tcpSideB.open();
    CHECK(tcpChannel.start(&err));

    // 等待全量轮询与首次自动校时完成
    const bool polled = pumpUntil([&]() {
        arp::rtdb::AnalogValue u2 = arp::rtdb::AnalogValue::empty();
        arp::rtdb::PowerValue ym1 = arp::rtdb::PowerValue::empty();
        return rtdb.readYc(2001, &u2) && u2.STATUS == 0
               && nearEq(u2.REALVALUE, -100000.0)
               && rtdb.readPower(4001, &ym1) && ym1.STATUS == 0
               && bus.holdingAt(1, 0x0400) >= 2020;
    });
    CHECK(polled);

    // 核对各类型遥测断面值与品质
    auto checkYc = [&](qint64 id, double expectedVal, std::int64_t expectedStatus) {
        arp::rtdb::AnalogValue v = arp::rtdb::AnalogValue::empty();
        CHECK(rtdb.readYc(id, &v));
        CHECK(v.STATUS == expectedStatus);
        if (expectedStatus == 0) {
            CHECK(nearEq(v.REALVALUE, expectedVal));
        }
    };
    checkYc(1001, 25.0, 0);          // F32 CDAB 250.0 * TIMESPARA(0.1)
    checkYc(1002, -12.5, 0);         // F32 CDAB -12.5
    checkYc(1003, 1234.5625, 0);     // F64 DCBA
    checkYc(1004, 4925.0, 0);        // BCD 0x4925
    checkYc(1005, 0.0, 0x80);        // BCD 0x12FA 非法码置 IV(0x80)
    checkYc(1006, 65530.0, 0);       // X16 无符号
    checkYc(1007, -6.0, 0);          // X16 有符号
    checkYc(1008, 12.0, 0);          // A@16 bit0:4 (低字 0x007C 低半字节)
    checkYc(1009, 7.0, 0);           // A@16 bit4:4 (低字 0x007C 次低半字节)
    checkYc(1010, 3.0, 0);           // A@16 bit16:4 (高字 0x00A3 低半字节)
    checkYc(1011, 10.0, 0);          // A@16 bit20:4 (高字 0x00A3 次低半字节)
    checkYc(2001, -100000.0, 0);     // 装置 2 覆盖规则 I32 BADC

    // 核对寄存器型遥信断面值
    arp::rtdb::DigitalValue d1 = arp::rtdb::DigitalValue::empty();
    arp::rtdb::DigitalValue d5 = arp::rtdb::DigitalValue::empty();
    arp::rtdb::DigitalValue d17 = arp::rtdb::DigitalValue::empty();
    CHECK(rtdb.readYx(3001, &d1) && nearEq(d1.REALVALUE, 1.0));
    CHECK(rtdb.readYx(3005, &d5) && nearEq(d5.REALVALUE, 1.0));
    CHECK(rtdb.readYx(3017, &d17) && nearEq(d17.REALVALUE, 43.0));

    // 核对 U64 遥脉断面值
    arp::rtdb::PowerValue pm = arp::rtdb::PowerValue::empty();
    CHECK(rtdb.readPower(4001, &pm) && nearEq(pm.REALVALUE, 4294967301.0, 1.0));

    // 核对自动校时寄存器（YMDhms）年份合法
    CHECK(bus.holdingAt(1, 0x0400) == static_cast<quint16>(QDate::currentDate().year()));

    // 下行控制与 RMW 验证辅助函数
    int lastResult = -1;
    bool gotResult = false;
    QObject::connect(&tcpChannel, &PortChannel::controlFinished,
                     [&](qint64, int, int res) {
                         lastResult = res;
                         gotResult = true;
                     });

    auto execCmd = [&](qint64 ctrlId, qint64 ctype, qint64 oper, double setVal) -> int {
        gotResult = false;
        lastResult = -1;
        const ControlBinding* cb = tcpChannel.findControl(ctrlId);
        CHECK(cb != nullptr);
        if (cb == nullptr) {
            return -1;
        }
        arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue::empty();
        cmd.CTRLSIGNALID = ctrlId;
        cmd.CONTROLTYPE = ctype;
        cmd.OPERTYPE = oper;
        cmd.SETTINGVALUE = setVal;
        cmd.controlStep = arp::scada::control_phase::Executing;
        CHECK(tcpChannel.handleCommand(*cb, cmd));
        CHECK(pumpUntil([&]() { return gotResult; }));
        return lastResult;
    };

    // 1) YK (8001): 合闸 -> 0x0301 写入 0xAA55；分闸 -> 0x0302 写入 0x00AA
    CHECK(execCmd(8001, arp::scada::control_type::SinglePoint, arp::scada::oper_type::Close, 0.0)
          == arp::scada::control_result::Success);
    CHECK(bus.holdingAt(1, 0x0301) == 0xAA55);
    CHECK(execCmd(8001, arp::scada::control_type::SinglePoint, arp::scada::oper_type::Trip, 0.0)
          == arp::scada::control_result::Success);
    CHECK(bus.holdingAt(1, 0x0302) == 0x00AA);

    // 2) YKB (8002): 0x0310 初始 0xA509，合闸将 bit4..6 改为 5 (0x0050) -> 0xA559；分闸改为 2 -> 0xA529
    CHECK(execCmd(8002, arp::scada::control_type::SinglePoint, arp::scada::oper_type::Close, 0.0)
          == arp::scada::control_result::Success);
    CHECK(bus.holdingAt(1, 0x0310) == 0xA559);
    CHECK(execCmd(8002, arp::scada::control_type::SinglePoint, arp::scada::oper_type::Trip, 0.0)
          == arp::scada::control_result::Success);
    CHECK(bus.holdingAt(1, 0x0310) == 0xA529);

    // 3) YT (8003): 工程量 12.5 经关联遥测 TIMESPARA=0.1 反算为 125.0f (0x42FA0000 -> CDAB: 0x0000, 0x42FA)
    CHECK(execCmd(8003, arp::scada::control_type::SetpointFloat, arp::scada::oper_type::Close, 12.5)
          == arp::scada::control_result::Success);
    CHECK(bus.holdingAt(1, 0x0320) == 0x0000);
    CHECK(bus.holdingAt(1, 0x0321) == 0x42FA);

    // 4) YTB (8004): 0x0330 初始 0xF05A，bit8..11 上限 10：设 12 被拒绝（原值不变），设 7 成功 -> 0xF75A
    CHECK(execCmd(8004, arp::scada::control_type::ModbusRegister, arp::scada::oper_type::Close, 12.0)
          == arp::scada::control_result::Rejected);
    CHECK(bus.holdingAt(1, 0x0330) == 0xF05A);
    CHECK(execCmd(8004, arp::scada::control_type::ModbusRegister, arp::scada::oper_type::Close, 7.0)
          == arp::scada::control_result::Success);
    CHECK(bus.holdingAt(1, 0x0330) == 0xF75A);

    tcpChannel.stop(false);

    // 5) Modbus RTU 跨寄存器 2 字 RMW (YKB=10,0314,1,14|4,000F0000) 闭环核对
    PortConfig rtuCfg;
    rtuCfg.kind = PortKind::ModbusRtu;
    rtuCfg.port.PORTID = 202;
    rtuCfg.port.IFOPENED = 1;
    rtuCfg.port.PORTTYPE = CommPortTypeSerial;
    rtuCfg.port.PORTPROTOCOLID = kProtocolIdModbusRtu;
    rtuCfg.port.POLLINGINTV = 50;
    rtuCfg.port.serial.PARAASYNBAUD = 19200;
    rtuCfg.port.serial.PARAASYNDATABIT = 8;
    rtuCfg.port.serial.PARAASYNSTOPBIT = SerialStopBitsOne;
    rtuCfg.deviceName = QStringLiteral("synthetic-rtu");
    rtuCfg.slaveAddress = 1;
    rtuCfg.timeout = modbusTimeoutConfig(PortKind::ModbusRtu, 19200);
    ControlBinding rtuCtrl;
    rtuCtrl.ctrlSignalId = 9001;
    rtuCtrl.unitPointNo = 1;
    rtuCtrl.pointId = 1;
    rtuCtrl.deviceAddress = 1;
    rtuCfg.controls.append(rtuCtrl);

    ModbusUnitModel rtuModel;
    CHECK(parseModbusModelText(QStringLiteral("YKB=10,0314,14|4,1,000F0000"), &rtuModel, true,
                               nullptr, &err));
    bindModbusUnitModel(0, 1, rtuModel, &rtuCfg);

    bus.setHolding(1, 0x0314, 0x1234);  // bit14..15 置 1 -> 0xD234
    bus.setHolding(1, 0x0315, 0xABCD);  // bit0..1 置 1   -> 0xABCF

    MemoryByteTransport rtuSideA;
    MemoryByteTransport rtuSideB;
    MemoryByteTransport::pair(&rtuSideA, &rtuSideB);
    QObject::connect(&rtuSideB, &ByteTransport::bytesReceived, [&](const QByteArray& bytes) {
        QByteArray reply;
        bus.replyRtu(bytes, &reply);
        if (!reply.isEmpty()) {
            rtuSideB.write(reply);
        }
    });

    ModbusRtuPortChannel rtuChannel(rtuCfg, &sink);
    rtuChannel.setTransports(&rtuSideA, nullptr);
    rtuSideA.open();
    rtuSideB.open();
    CHECK(rtuChannel.start(&err));

    bool rtuDone = false;
    int rtuRes = -1;
    QObject::connect(&rtuChannel, &PortChannel::controlFinished,
                     [&](qint64, int, int res) {
                         rtuRes = res;
                         rtuDone = true;
                     });
    arp::rtdb::CommandValue rtuCmd = arp::rtdb::CommandValue::empty();
    rtuCmd.CTRLSIGNALID = 9001;
    rtuCmd.CONTROLTYPE = arp::scada::control_type::SinglePoint;
    rtuCmd.OPERTYPE = arp::scada::oper_type::Close;
    rtuCmd.controlStep = arp::scada::control_phase::Executing;
    CHECK(rtuChannel.handleCommand(*rtuChannel.findControl(9001), rtuCmd));
    CHECK(pumpUntil([&]() { return rtuDone; }));
    CHECK(rtuRes == arp::scada::control_result::Success);
    CHECK(bus.holdingAt(1, 0x0314) == 0xD234);
    CHECK(bus.holdingAt(1, 0x0315) == 0xABCF);

    rtuChannel.stop(false);
    rtdb.close();
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    arp::core::Cli cli(kProgram, "用法：arp_front_modbus_model_check [--help | --version]");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    QCoreApplication app(argc, argv);

    runE2eChecks();
    if (gFails > 0) {
        std::fprintf(stderr, "%s: %d 项断言失败\n", kProgram, gFails);
        return 1;
    }
    std::printf("front modbus model e2e ok\n");
    return 0;
}
