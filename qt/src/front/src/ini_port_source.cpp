#include "arp/front/ini_port_source.h"

#include "arp/front/front_log.h"
#include "arp/scada/records.h"

#include <QtCore/QFileInfo>
#include <QtCore/QSettings>
#include <QtCore/QStringList>
#include <QtCore/QVariant>

#include <cstddef>

namespace arp {
namespace front {

namespace {

const char kSectionPrefix[] = "CFGCOMMPORT.";
const char kHostSectionPrefix[] = "CFGHOST.";
const char kYxPrefix[] = "YX.";
const char kYcPrefix[] = "YC.";
const char kYkPrefix[] = "YK.";
const char kYsPrefix[] = "YS.";
const char kYmPrefix[] = "YM.";

qint64 readInt(const QSettings& settings, const char* key, qint64 fallback)
{
    return settings.value(QString::fromLatin1(key), fallback).toLongLong();
}

QString readText(const QSettings& settings, const char* key)
{
    return settings.value(QString::fromLatin1(key)).toString();
}

// 读一个点的绑定。键形如 YX.1001，值为信号号。
bool readPoint(const QSettings& settings, const QString& key, PortConfig* config, QString* error)
{
    const bool isYx = key.startsWith(QString::fromLatin1(kYxPrefix));
    const bool isYm = key.startsWith(QString::fromLatin1(kYmPrefix));
    const QString pointText = key.mid(3);
    bool pointOk = false;
    bool signalOk = false;
    const int pointId = pointText.toInt(&pointOk);
    const qint64 signalId = settings.value(key).toLongLong(&signalOk);
    if (!pointOk || !signalOk || pointId < 0 || signalId <= 0) {
        *error = QStringLiteral("点绑定 %1 的点号或信号号不合法").arg(key);
        return false;
    }
    PointBinding point;
    point.role = isYx ? protocol::RoleDigital : (isYm ? protocol::RolePower : protocol::RoleAnalog);
    point.pointId = pointId;
    point.signalId = signalId;
    config->points.append(point);
    return true;
}

// 读一个遥控绑定。键形如 YK.<CTRLSIGNALID>，值为本端口的点号。
bool readControl(const QSettings& settings, const QString& key, PortConfig* config, QString* error)
{
    bool ctrlOk = false;
    bool pointOk = false;
    const qint64 ctrlSignalId = key.mid(3).toLongLong(&ctrlOk);
    const int pointId = settings.value(key).toInt(&pointOk);
    if (!ctrlOk || !pointOk || ctrlSignalId <= 0 || pointId < 0) {
        *error = QStringLiteral("遥控绑定 %1 的信号号或点号不合法").arg(key);
        return false;
    }
    ControlBinding control;
    control.ctrlSignalId = ctrlSignalId;
    control.pointId = pointId;
    config->controls.append(control);
    return true;
}

// 读一个遥设（ARPSET）绑定。键形如 YS.<YSSIGNALID>，值为本端口的点号。
bool readSetpoint(const QSettings& settings, const QString& key, PortConfig* config, QString* error)
{
    bool ysOk = false;
    bool pointOk = false;
    const qint64 ysSignalId = key.mid(3).toLongLong(&ysOk);
    const int pointId = settings.value(key).toInt(&pointOk);
    if (!ysOk || !pointOk || ysSignalId <= 0 || pointId < 0) {
        *error = QStringLiteral("遥设绑定 %1 的信号号或点号不合法").arg(key);
        return false;
    }
    ControlBinding control;
    control.ctrlSignalId = ysSignalId;
    control.targetKind = 1;  // arp::rtdb::SetpointTargetArpSet
    control.pointId = pointId;
    control.controlType = config->defaultSetpointType;
    control.setpointType = config->defaultSetpointType;
    control.setpointSbo = config->defaultSetpointSbo;
    config->controls.append(control);
    return true;
}

void readNet(const QSettings& settings, PortConfig* config)
{
    protocol::CommPortLink& port = config->port;
    port.net.PARANETPORT = static_cast<int>(readInt(settings, "PARANETPORT", 0));
    port.net.useBackup = false;
    port.net.PARANETADDR = readText(settings, "PARANETADDR");
    port.net.PARANETADDRB = readText(settings, "PARANETADDRB");
}

void readSerial(const QSettings& settings, PortConfig* config)
{
    protocol::SerialLink& serial = config->port.serial;
    serial.PARAASYNMODE = static_cast<int>(readInt(settings, "PARAASYNMODE", 0));
    serial.PARAASYNBAUD = static_cast<int>(readInt(settings, "PARAASYNBAUD", 9600));
    serial.PARAASYNDATABIT = static_cast<int>(readInt(settings, "PARAASYNDATABIT", 8));
    serial.PARAASYNSTOPBIT =
        static_cast<int>(readInt(settings, "PARAASYNSTOPBIT", protocol::SerialStopBitsOne));
    serial.PARAASYNCHECKBIT = static_cast<int>(readInt(settings, "PARAASYNCHECKBIT", 0));
    config->deviceName = readText(settings, "DEVICENAME");
    config->deviceNameB = readText(settings, "DEVICENAMEB");
}

void readCan(const QSettings& settings, PortConfig* config)
{
    protocol::CanLink& can = config->port.can;
    can.PARACANMODE = static_cast<int>(readInt(settings, "PARACANMODE", 0));
    can.PARACANSPEED = static_cast<int>(readInt(settings, "PARACANSPEED", 0));
}

void readDualNet(const QSettings& settings, PortConfig* config)
{
    protocol::DualNetBinding& binding = config->binding;
    binding.doubleNet = static_cast<int>(readInt(settings, "DOUBLENET", 0));
    binding.bDoubleNet = static_cast<int>(readInt(settings, "BDOUBLENET", binding.doubleNet));
    binding.doubleMainOrMainSlave = static_cast<int>(readInt(settings, "DOUBLEMAINORMAINSLAVE", 0));
    binding.protocolsId = readInt(settings, "PROTOCOLSID", 0);
    binding.aYxId = readInt(settings, "AYXID", 0);
    binding.bYxId = readInt(settings, "BYXID", 0);
    binding.aChannelUsingYxId = readInt(settings, "ACHANNELUSINGYXID", 0);
    binding.bChannelUsingYxId = readInt(settings, "BCHANNELUSINGYXID", 0);
    binding.portA = static_cast<int>(readInt(settings, "PORTA", 0));
    binding.portB = static_cast<int>(readInt(settings, "PORTB", 0));
}

const char* const kIec104Keys[] = {"ISOLATION", "GIPERIOD",     "CIPERIOD",     "CSPERIOD",
                                    "QCC",       "CP56TIMEBASE", "ONEWAYTIMEOUT"};

// 当前段里出现的 IEC 104 键，交给 applyIec104Keys：没写的键不覆盖库里的取值。
void readIec104Options(const QSettings& settings, Iec104Options* options)
{
    QHash<QString, QString> keys;
    for (std::size_t i = 0; i < sizeof(kIec104Keys) / sizeof(kIec104Keys[0]); ++i) {
        const QString key = QString::fromLatin1(kIec104Keys[i]);
        if (settings.contains(key)) {
            keys.insert(key, settings.value(key).toString());
        }
    }
    applyIec104Keys(keys, options);
}

const char* const kModbusTimeoutKeys[] = {
    "RESPONSETIMEOUT", "RETRYCOUNT",
    "MODBUSDIFC",      "MODBUS_DI_FC",
    "MODBUSAIFC",      "MODBUS_AI_FC",
    "MODBUSAITYPE",    "MODBUS_AI_TYPE",
    "MODBUSWORDSWAP",  "MODBUS_WORDSWAP",
    "MODBUSBYTEORDER", "MODBUS_BYTE_ORDER",
    "MODBUSBLOCKREAD", "MODBUS_BLOCK_READ",
    "FRAMEINTV",       "MODBUSFRAMEINTV",
    "MODBUS_FRAME_INTV",
    "CSPERIOD",        "MODBUSCSPERIOD"
};
const char* const kIec61850Keys[] = {
    "ARCBNO",         "BRCBNO",          "ENTRYIDDIR",   "KEEPALIVEMS",  "REQUESTTIMEOUTMS",
    "RCBSILENTMS",    "AWAITCMDTERM",    "CHECKBITS",    "CONTROLCHECKBITS",
    "OSITSEL",        "OSISSEL",         "OSIPSEL",      "OSIAPTITLE",   "OSIAEQUAL",
    "LOCALOSITSEL",   "LOCALOSISSEL",    "LOCALOSIPSEL", "CALLINGAPTITLE", "CALLINGAEQUAL"
};
const char* const kControlSchedulerKeys[] = {
    "CTRLBURST", "POLLGUARDMS", "MANUALHOLDMS", "CTRLQUEUE", "SETPOINTTYPE", "SETPOINTSBO"
};

QString readIniSettingString(const QSettings& settings, const QString& key)
{
    const QVariant val = settings.value(key);
    if (val.type() == QVariant::StringList) {
        return val.toStringList().join(QLatin1Char(','));
    }
    return val.toString();
}

QString firstPresentKey(const QHash<QString, QString>& keys, const char* primary,
                        const char* alias)
{
    const QString p = QString::fromLatin1(primary);
    if (keys.contains(p)) {
        return keys.value(p).trimmed();
    }
    if (alias != nullptr) {
        const QString a = QString::fromLatin1(alias);
        if (keys.contains(a)) {
            return keys.value(a).trimmed();
        }
    }
    return QString();
}

ModbusDataType parseModbusDataType(const QString& text, ModbusDataType fallback)
{
    const QString upper = text.trimmed().toUpper();
    if (upper == QStringLiteral("UINT16") || upper == QStringLiteral("U16")
        || upper == QStringLiteral("0")) {
        return ModbusDataType::Uint16;
    }
    if (upper == QStringLiteral("INT16") || upper == QStringLiteral("S16")
        || upper == QStringLiteral("I16") || upper == QStringLiteral("1")) {
        return ModbusDataType::Int16;
    }
    if (upper == QStringLiteral("FLOAT32") || upper == QStringLiteral("FLOAT")
        || upper == QStringLiteral("F32") || upper == QStringLiteral("2")) {
        return ModbusDataType::Float32;
    }
    if (upper == QStringLiteral("UINT32") || upper == QStringLiteral("U32")
        || upper == QStringLiteral("3")) {
        return ModbusDataType::Uint32;
    }
    if (upper == QStringLiteral("INT32") || upper == QStringLiteral("S32")
        || upper == QStringLiteral("I32") || upper == QStringLiteral("4")) {
        return ModbusDataType::Int32;
    }
    if (upper == QStringLiteral("MIXED16") || upper == QStringLiteral("X16")
        || upper == QStringLiteral("5")) {
        return ModbusDataType::Mixed16;
    }
    if (upper == QStringLiteral("MIXED32") || upper == QStringLiteral("Y32")
        || upper == QStringLiteral("6")) {
        return ModbusDataType::Mixed32;
    }
    if (upper == QStringLiteral("DOUBLE64") || upper == QStringLiteral("DOUBLE")
        || upper == QStringLiteral("FLOAT64") || upper == QStringLiteral("F64")
        || upper == QStringLiteral("7")) {
        return ModbusDataType::Double64;
    }
    if (upper == QStringLiteral("BCD") || upper == QStringLiteral("BCD16")
        || upper == QStringLiteral("8")) {
        return ModbusDataType::Bcd16;
    }
    if (upper == QStringLiteral("UINT64") || upper == QStringLiteral("U64")
        || upper == QStringLiteral("9")) {
        return ModbusDataType::Uint64;
    }
    return fallback;
}

bool isSetpointControlType(int controlType)
{
    return controlType == arp::scada::control_type::ModbusRegister
           || arp::scada::control_type::isSetpoint(controlType);
}

ControlBinding* findTargetControlForRule(PortConfig* config, qint64 unitId, int deviceIndex,
                                         bool wantSetpoint)
{
    for (int pass = 0; pass < 4; ++pass) {
        for (int i = 0; i < config->controls.size(); ++i) {
            ControlBinding& cb = config->controls[i];
            if (cb.unitId != unitId || cb.modbusKind != ModbusControlKind::Legacy) {
                continue;
            }
            const bool isSetpointBinding =
                (cb.targetKind == 1) || isSetpointControlType(cb.controlType);
            const bool typeMatches = isSetpointBinding == wantSetpoint;
            if ((pass == 0 || pass == 1) && !typeMatches) {
                continue;
            }
            const bool matchUnitPt = (pass == 0 || pass == 2);
            if (matchUnitPt) {
                if (cb.unitPointNo > 0 && cb.unitPointNo == deviceIndex) {
                    return &cb;
                }
            } else {
                if (cb.pointId == deviceIndex) {
                    return &cb;
                }
            }
        }
    }
    return nullptr;
}

void readModbusIniRules(const QSettings& settings, PortConfig* config, QString* error)
{
    if (!isModbusKind(config->kind)) {
        return;
    }
    QStringList ruleTexts;
    if (settings.contains(QStringLiteral("MODBUSRULES"))) {
        ruleTexts.append(readIniSettingString(settings, QStringLiteral("MODBUSRULES")));
    }
    const QStringList allKeys = settings.allKeys();
    for (int i = 0; i < allKeys.size(); ++i) {
        const QString& key = allKeys.at(i);
        const QString upper = key.trimmed().toUpper();
        if (upper.startsWith(QStringLiteral("PARAM."))) {
            ruleTexts.append(readIniSettingString(settings, key));
        }
    }
    if (ruleTexts.isEmpty()) {
        return;
    }
    protocol::ModbusUnitModel model;
    QString parseErr;
    if (!protocol::parseModbusModelText(ruleTexts.join(QLatin1Char('\n')), &model, true, nullptr,
                                        &parseErr)) {
        if (error != nullptr) {
            *error = QStringLiteral("端口 %1 Modbus 规则错误：%2")
                         .arg(static_cast<qlonglong>(config->port.PORTID))
                         .arg(parseErr);
        } else {
            logError(QStringLiteral("端口 %1 front.ini Modbus 规则错误：%2")
                         .arg(static_cast<qlonglong>(config->port.PORTID))
                         .arg(parseErr));
        }
        return;
    }
    if (model.isEmpty()) {
        return;
    }
    // front.ini 覆盖单从站或未关联装置（unitId=0）的规则。
    const qint64 targetUnitId =
        config->modbusUnits.size() == 1 ? config->modbusUnits.at(0).unitId : 0;
    const int targetSlave = config->modbusUnits.size() == 1
                                ? config->modbusUnits.at(0).slaveAddress
                                : config->slaveAddress;
    for (int i = 0; i < config->controls.size(); ++i) {
        if (config->controls.at(i).unitId == targetUnitId) {
            config->controls[i].modbusKind = ModbusControlKind::Legacy;
        }
    }
    for (int i = config->modbusUnits.size() - 1; i >= 0; --i) {
        if (config->modbusUnits.at(i).unitId == targetUnitId) {
            config->modbusUnits.remove(i);
        }
    }
    bindModbusUnitModel(targetUnitId, targetSlave, model, config);
}

// 当前段里出现的 Modbus 超时键，交给 applyModbusTimeoutKeys：没写的键不覆盖已有取值。
void readModbusTimeout(const QSettings& settings, PortConfig* config)
{
    QHash<QString, QString> keys;
    for (std::size_t i = 0; i < sizeof(kModbusTimeoutKeys) / sizeof(kModbusTimeoutKeys[0]); ++i) {
        const QString key = QString::fromLatin1(kModbusTimeoutKeys[i]);
        if (settings.contains(key)) {
            keys.insert(key, settings.value(key).toString());
        }
    }
    applyModbusTimeoutKeys(keys, config);
}

void readIec61850Options(const QSettings& settings, Iec61850UnitConfig* config)
{
    QHash<QString, QString> keys;
    for (std::size_t i = 0; i < sizeof(kIec61850Keys) / sizeof(kIec61850Keys[0]); ++i) {
        const QString key = QString::fromLatin1(kIec61850Keys[i]);
        if (settings.contains(key)) {
            keys.insert(key, settings.value(key).toString());
        }
    }
    applyIec61850Keys(keys, config);
}

void readControlSchedulerOptions(const QSettings& settings, PortConfig* config)
{
    QHash<QString, QString> keys;
    for (std::size_t i = 0; i < sizeof(kControlSchedulerKeys) / sizeof(kControlSchedulerKeys[0]);
         ++i) {
        const QString key = QString::fromLatin1(kControlSchedulerKeys[i]);
        if (settings.contains(key)) {
            keys.insert(key, settings.value(key).toString());
        }
    }
    applyControlSchedulerKeys(keys, config);
}

// 对上转发通道段 [CFGHOST.<ID>] 的本机键。有键才覆盖库里装配出的值。
void readHostKeys(const QSettings& settings, PortConfig* config)
{
    QHash<QString, QString> keys;
    const QStringList allKeys = settings.allKeys();
    for (int i = 0; i < allKeys.size(); ++i) {
        const QString& key = allKeys.at(i);
        keys.insert(key.trimmed().toUpper(), settings.value(key).toString());
    }
    applyForwardKeys(keys, config);
}

// 读一个端口段。段内键名即列名，缺省值取 CFGCOMMPORT 权威编码。
bool readSection(QSettings* settings, const QString& group, PortConfig* config, QString* error)
{
    settings->beginGroup(group);
    protocol::CommPortLink& port = config->port;
    port.PORTID = readInt(*settings, "PORTID", 0);
    port.PORTPROTOCOLID = readInt(*settings, "PORTPROTOCOLID", 0);
    port.PORTTYPE =
        static_cast<int>(readInt(*settings, "PORTTYPE", protocol::CommPortTypeNetwork));
    port.IFOPENED = static_cast<int>(readInt(*settings, "IFOPENED", 1));
    port.MAINSLAVE = static_cast<int>(readInt(*settings, "MAINSLAVE", 0));
    port.POLLINGINTV = static_cast<int>(readInt(*settings, "POLLINGINTV", 1000));
    port.IDLEINTV = static_cast<int>(readInt(*settings, "IDLEINTV", 0));
    port.PORTLOGICID = readInt(*settings, "PORTLOGICID", port.PORTID);
    port.NODEALIAID = readInt(*settings, "NODEALIAID", 0);
    port.SITEID = readInt(*settings, "SITEID", 0);
    port.PORTINSECTID = static_cast<int>(readInt(*settings, "PORTINSECTID", 0));
    port.SLAVEPORTINSECTID = static_cast<int>(readInt(*settings, "SLAVEPORTINSECTID", 0));
    port.PORTUSAGE =
        static_cast<int>(readInt(*settings, "PORTUSAGE", protocol::CommPortUsageAcquisition));
    readNet(*settings, config);
    readSerial(*settings, config);
    readCan(*settings, config);
    readDualNet(*settings, config);
    config->commonAddress = static_cast<int>(readInt(*settings, "COMMONADDRESS", 1));
    config->slaveAddress = static_cast<int>(readInt(*settings, "SLAVEADDRESS", 1));
    config->kind = portKindOf(port.PORTPROTOCOLID);
    readIec104Options(*settings, &config->iec104);
    config->timeout = modbusTimeoutConfig(config->kind, port.serial.PARAASYNBAUD);
    readModbusTimeout(*settings, config);
    readControlSchedulerOptions(*settings, config);
    readIec61850Options(*settings, &config->iec61850);

    bool ok = true;
    const QStringList keys = settings->allKeys();
    for (int i = 0; ok && i < keys.size(); ++i) {
        const QString& key = keys.at(i);
        if (key.startsWith(QString::fromLatin1(kYxPrefix))
            || key.startsWith(QString::fromLatin1(kYcPrefix))
            || key.startsWith(QString::fromLatin1(kYmPrefix))) {
            ok = readPoint(*settings, key, config, error);
        } else if (key.startsWith(QString::fromLatin1(kYkPrefix))) {
            ok = readControl(*settings, key, config, error);
        } else if (key.startsWith(QString::fromLatin1(kYsPrefix))) {
            ok = readSetpoint(*settings, key, config, error);
        }
    }
    if (ok) {
        QString ruleErr;
        readModbusIniRules(*settings, config, &ruleErr);
        if (!ruleErr.isEmpty()) {
            *error = ruleErr;
            ok = false;
        }
    }
    settings->endGroup();
    if (ok && port.PORTID <= 0) {
        *error = QStringLiteral("段 %1 缺少 PORTID").arg(group);
        ok = false;
    }
    return ok;
}

}  // namespace

void applyIec104Keys(const QHash<QString, QString>& keys, Iec104Options* options)
{
    const QString isolation = QStringLiteral("ISOLATION");
    if (keys.contains(isolation)) {
        options->isolation = keys.value(isolation).trimmed().toUpper() == QStringLiteral("FORWARD")
                                 ? Isolation::Forward
                                 : Isolation::None;
    }
    bool ok = false;
    const int gi = keys.value(QStringLiteral("GIPERIOD")).toInt(&ok);
    if (ok) {
        options->giPeriodSec = gi;
    }
    const int ci = keys.value(QStringLiteral("CIPERIOD")).toInt(&ok);
    if (ok) {
        options->ciPeriodSec = ci;
    }
    const int cs = keys.value(QStringLiteral("CSPERIOD")).toInt(&ok);
    if (ok) {
        options->csPeriodSec = cs;
    }
    const int qcc = keys.value(QStringLiteral("QCC")).toInt(&ok);
    if (ok) {
        options->qcc = qcc & 0xFF;
    }
    const QString timeBase = QStringLiteral("CP56TIMEBASE");
    if (keys.contains(timeBase)) {
        options->cp56Local = keys.value(timeBase).trimmed().toUpper() == QStringLiteral("LOCAL");
    }
    const int oneWay = keys.value(QStringLiteral("ONEWAYTIMEOUT")).toInt(&ok);
    if (ok && oneWay > 0) {
        options->oneWayTimeoutSec = oneWay;
    }
}

void applyModbusTimeoutKeys(const QHash<QString, QString>& keys, PortConfig* config)
{
    const bool isPolledBus = isModbusKind(config->kind) || config->kind == PortKind::Iec103
                             || config->kind == PortKind::Can;
    if (!isPolledBus) {
        return;
    }
    bool ok = false;
    const int timeoutMs = keys.value(QStringLiteral("RESPONSETIMEOUT")).trimmed().toInt(&ok);
    if (ok && timeoutMs > 0) {
        config->timeout.ackTimeoutMs = timeoutMs;
    }
    const int retries = keys.value(QStringLiteral("RETRYCOUNT")).trimmed().toInt(&ok);
    if (ok && retries >= 0) {
        config->timeout.retryLimit = retries;
    }
    if (!isModbusKind(config->kind)) {
        return;
    }
    const QString diFcText = firstPresentKey(keys, "MODBUSDIFC", "MODBUS_DI_FC");
    if (!diFcText.isEmpty()) {
        const int fc = diFcText.toInt(&ok);
        if (ok && (fc == 1 || fc == 2)) {
            config->modbusDigitalFunction = fc;
        }
    }
    const QString aiFcText = firstPresentKey(keys, "MODBUSAIFC", "MODBUS_AI_FC");
    if (!aiFcText.isEmpty()) {
        const int fc = aiFcText.toInt(&ok);
        if (ok && (fc == 3 || fc == 4)) {
            config->modbusAnalogFunction = fc;
        }
    }
    const QString aiTypeText = firstPresentKey(keys, "MODBUSAITYPE", "MODBUS_AI_TYPE");
    if (!aiTypeText.isEmpty()) {
        config->modbusAnalogType = parseModbusDataType(aiTypeText, config->modbusAnalogType);
    }
    const QString swapText = firstPresentKey(keys, "MODBUSWORDSWAP", "MODBUS_WORDSWAP");
    if (!swapText.isEmpty()) {
        const int v = swapText.toInt(&ok);
        if (ok) {
            config->modbusWordSwap = v != 0;
        } else {
            const QString u = swapText.toUpper();
            config->modbusWordSwap = (u == QStringLiteral("TRUE") || u == QStringLiteral("YES")
                                      || u == QStringLiteral("CDAB"));
        }
        if (config->modbusWordSwap && config->modbusByteOrder == protocol::ModbusByteOrder::Normal) {
            config->modbusByteOrder = protocol::ModbusByteOrder::LowFirst;
        }
    }
    const QString byteOrderText = firstPresentKey(keys, "MODBUSBYTEORDER", "MODBUS_BYTE_ORDER");
    if (!byteOrderText.isEmpty()) {
        config->modbusByteOrder =
            protocol::parseModbusByteOrder(byteOrderText, config->modbusByteOrder);
        config->modbusWordSwap = (config->modbusByteOrder == protocol::ModbusByteOrder::LowFirst);
    }
    const QString blockText = firstPresentKey(keys, "MODBUSBLOCKREAD", "MODBUS_BLOCK_READ");
    if (!blockText.isEmpty()) {
        const int v = blockText.toInt(&ok);
        if (ok) {
            config->modbusBlockRead = v != 0;
        } else {
            const QString u = blockText.toUpper();
            config->modbusBlockRead = !(u == QStringLiteral("FALSE") || u == QStringLiteral("NO")
                                        || u == QStringLiteral("OFF"));
        }
    }
    QString frameIntvText = firstPresentKey(keys, "FRAMEINTV", "MODBUSFRAMEINTV");
    if (frameIntvText.isEmpty()) {
        frameIntvText = keys.value(QStringLiteral("MODBUS_FRAME_INTV")).trimmed();
    }
    if (!frameIntvText.isEmpty()) {
        const int intv = frameIntvText.toInt(&ok);
        if (ok && intv >= 0) {
            config->modbusFrameIntervalMs = intv;
        }
    }
    const QString csText = firstPresentKey(keys, "CSPERIOD", "MODBUSCSPERIOD");
    if (!csText.isEmpty()) {
        const int cs = csText.toInt(&ok);
        if (ok && cs >= 0) {
            config->modbusCsPeriodSec = cs;
        }
    }
}

void bindModbusUnitModel(qint64 unitId, int slaveAddress, const protocol::ModbusUnitModel& model,
                         PortConfig* config)
{
    if (config == nullptr || model.isEmpty()) {
        return;
    }
    for (int i = 0; i < model.ykRules.size(); ++i) {
        const protocol::ModbusYkRule& rule = model.ykRules.at(i);
        ControlBinding* cb =
            findTargetControlForRule(config, unitId, static_cast<int>(rule.deviceIndex), false);
        if (cb != nullptr) {
            cb->modbusKind = ModbusControlKind::Yk;
            cb->ykRule = rule;
        }
    }
    for (int i = 0; i < model.ykbRules.size(); ++i) {
        const protocol::ModbusYkbRule& rule = model.ykbRules.at(i);
        ControlBinding* cb =
            findTargetControlForRule(config, unitId, static_cast<int>(rule.deviceIndex), false);
        if (cb != nullptr) {
            cb->modbusKind = ModbusControlKind::Ykb;
            cb->ykbRule = rule;
        }
    }
    for (int i = 0; i < model.ytRules.size(); ++i) {
        const protocol::ModbusYtRule& rule = model.ytRules.at(i);
        ControlBinding* cb =
            findTargetControlForRule(config, unitId, static_cast<int>(rule.deviceIndex), true);
        if (cb != nullptr) {
            cb->modbusKind = ModbusControlKind::Yt;
            cb->ytRule = rule;
        }
    }
    for (int i = 0; i < model.ytbRules.size(); ++i) {
        const protocol::ModbusYtbRule& rule = model.ytbRules.at(i);
        ControlBinding* cb =
            findTargetControlForRule(config, unitId, static_cast<int>(rule.deviceIndex), true);
        if (cb != nullptr) {
            cb->modbusKind = ModbusControlKind::Ytb;
            cb->ytbRule = rule;
        }
    }
    ModbusUnitRuntime rt;
    rt.unitId = unitId;
    rt.slaveAddress = slaveAddress;
    rt.model = model;
    config->modbusUnits.append(rt);
}

void applyControlSchedulerKeys(const QHash<QString, QString>& keys, PortConfig* config)
{
    if (config == nullptr || keys.isEmpty()) {
        return;
    }
    bool ok = false;
    const int burst = keys.value(QStringLiteral("CTRLBURST")).trimmed().toInt(&ok);
    if (ok && burst > 0) {
        config->ctrlBurst = burst;
    }
    const int guardMs = keys.value(QStringLiteral("POLLGUARDMS")).trimmed().toInt(&ok);
    if (ok && guardMs >= 0) {
        config->pollGuardMs = guardMs;
    }
    const int holdMs = keys.value(QStringLiteral("MANUALHOLDMS")).trimmed().toInt(&ok);
    if (ok && holdMs >= 0) {
        config->manualHoldMs = holdMs;
    }
    const int queueLim = keys.value(QStringLiteral("CTRLQUEUE")).trimmed().toInt(&ok);
    if (ok && queueLim > 0) {
        config->ctrlQueueLimit = queueLim;
    }
    bool spTypeChanged = false;
    const QString spTypeText = keys.value(QStringLiteral("SETPOINTTYPE")).trimmed().toUpper();
    if (!spTypeText.isEmpty()) {
        const int spInt = spTypeText.toInt(&ok);
        if (ok && arp::scada::control_type::isSetpoint(spInt)) {
            config->defaultSetpointType = spInt;
            spTypeChanged = true;
        } else if (spTypeText == QStringLiteral("NORM")
                   || spTypeText == QStringLiteral("NORMALIZED")) {
            config->defaultSetpointType = arp::scada::control_type::SetpointNormalized;
            spTypeChanged = true;
        } else if (spTypeText == QStringLiteral("SCALED")) {
            config->defaultSetpointType = arp::scada::control_type::SetpointScaled;
            spTypeChanged = true;
        } else if (spTypeText == QStringLiteral("FLOAT")
                   || spTypeText == QStringLiteral("SHORTFLOAT")) {
            config->defaultSetpointType = arp::scada::control_type::SetpointFloat;
            spTypeChanged = true;
        }
    }
    bool spSboChanged = false;
    const QString spSboText = keys.value(QStringLiteral("SETPOINTSBO")).trimmed().toUpper();
    if (!spSboText.isEmpty()) {
        const int v = spSboText.toInt(&ok);
        if (ok) {
            config->defaultSetpointSbo = (v != 0);
            spSboChanged = true;
        } else {
            config->defaultSetpointSbo = (spSboText == QStringLiteral("TRUE")
                                          || spSboText == QStringLiteral("YES")
                                          || spSboText == QStringLiteral("ON"));
            spSboChanged = true;
        }
    }
    if (spTypeChanged || spSboChanged) {
        for (int i = 0; i < config->controls.size(); ++i) {
            ControlBinding& cb = config->controls[i];
            if (cb.targetKind == 1) {
                if (spTypeChanged) {
                    cb.setpointType = config->defaultSetpointType;
                    cb.controlType = config->defaultSetpointType;
                }
                if (spSboChanged) {
                    cb.setpointSbo = config->defaultSetpointSbo;
                }
            }
        }
    }
}

void applyIec61850Keys(const QHash<QString, QString>& keys, Iec61850UnitConfig* config)
{
    if (config == nullptr || keys.isEmpty()) {
        return;
    }
    const auto parseHexSelector = [](const QString& raw, QByteArray* out) -> bool {
        QString cleaned;
        const QString trimmed = raw.trimmed();
        int start = 0;
        if (trimmed.startsWith(QStringLiteral("0x")) || trimmed.startsWith(QStringLiteral("0X"))) {
            start = 2;
        }
        for (int i = start; i < trimmed.size(); ++i) {
            const QChar ch = trimmed.at(i);
            if (ch.isSpace() || ch == QLatin1Char('-') || ch == QLatin1Char(':')) {
                continue;
            }
            const ushort u = ch.unicode();
            const bool isHex = (u >= '0' && u <= '9') || (u >= 'a' && u <= 'f')
                               || (u >= 'A' && u <= 'F');
            if (!isHex) {
                return false;
            }
            cleaned.append(ch);
        }
        if (cleaned.isEmpty() || (cleaned.size() % 2) != 0 || cleaned.size() > 64) {
            return false;
        }
        *out = QByteArray::fromHex(cleaned.toLatin1());
        return !out->isEmpty();
    };
    const auto parseOidArcs = [](const QString& raw, QVector<quint32>* out) -> bool {
        QString norm = raw.trimmed();
        if (norm.isEmpty()) {
            return false;
        }
        for (int i = 0; i < norm.size(); ++i) {
            const QChar ch = norm.at(i);
            if (ch == QLatin1Char('.') || ch.isSpace()) {
                norm[i] = QLatin1Char(',');
            }
        }
        const QStringList parts = norm.split(QLatin1Char(','));
        QVector<quint32> arcs;
        for (int i = 0; i < parts.size(); ++i) {
            const QString tok = parts.at(i).trimmed();
            if (tok.isEmpty()) {
                continue;
            }
            bool arcOk = false;
            const quint32 v = tok.toUInt(&arcOk);
            if (!arcOk) {
                return false;
            }
            arcs.append(v);
        }
        if (arcs.size() < 2 || arcs.at(0) > 2 || (arcs.at(0) < 2 && arcs.at(1) >= 40)) {
            return false;
        }
        *out = arcs;
        return true;
    };

    bool ok = false;
    const int aRcb = keys.value(QStringLiteral("ARCBNO")).trimmed().toInt(&ok);
    if (ok && aRcb > 0) {
        config->aRcbNo = aRcb;
    }
    const int bRcb = keys.value(QStringLiteral("BRCBNO")).trimmed().toInt(&ok);
    if (ok && bRcb > 0) {
        config->bRcbNo = bRcb;
    }
    const QString entryDir = keys.value(QStringLiteral("ENTRYIDDIR")).trimmed();
    if (!entryDir.isEmpty()) {
        config->entryIdDir = entryDir;
    }
    const int ka = keys.value(QStringLiteral("KEEPALIVEMS")).trimmed().toInt(&ok);
    if (ok && ka > 0) {
        config->keepaliveIntervalMs = ka;
    }
    const int reqTo = keys.value(QStringLiteral("REQUESTTIMEOUTMS")).trimmed().toInt(&ok);
    if (ok && reqTo > 0) {
        config->requestTimeoutMs = reqTo;
    }
    const int silent = keys.value(QStringLiteral("RCBSILENTMS")).trimmed().toInt(&ok);
    if (ok && silent >= 0) {
        config->rcbSilentTimeoutMs = silent;
    }

    QByteArray sel;
    if (parseHexSelector(keys.value(QStringLiteral("OSITSEL")), &sel)) {
        config->osi.remoteTsel = sel;
    }
    if (parseHexSelector(keys.value(QStringLiteral("OSISSEL")), &sel)) {
        config->osi.remoteSsel = sel;
    }
    if (parseHexSelector(keys.value(QStringLiteral("OSIPSEL")), &sel)) {
        config->osi.remotePsel = sel;
    }
    if (parseHexSelector(keys.value(QStringLiteral("LOCALOSITSEL")), &sel)) {
        config->osi.localTsel = sel;
    }
    if (parseHexSelector(keys.value(QStringLiteral("LOCALOSISSEL")), &sel)) {
        config->osi.localSsel = sel;
    }
    if (parseHexSelector(keys.value(QStringLiteral("LOCALOSIPSEL")), &sel)) {
        config->osi.localPsel = sel;
    }
    QVector<quint32> arcs;
    if (parseOidArcs(keys.value(QStringLiteral("OSIAPTITLE")), &arcs)) {
        config->osi.calledApTitle = arcs;
    }
    if (parseOidArcs(keys.value(QStringLiteral("CALLINGAPTITLE")), &arcs)) {
        config->osi.callingApTitle = arcs;
    }
    const int aeQual = keys.value(QStringLiteral("OSIAEQUAL")).trimmed().toInt(&ok);
    if (ok && aeQual >= 0) {
        config->osi.calledAeQualifier = aeQual;
    }
    const int callingAe = keys.value(QStringLiteral("CALLINGAEQUAL")).trimmed().toInt(&ok);
    if (ok && callingAe >= 0) {
        config->osi.callingAeQualifier = callingAe;
    }
    const QString awaitTermText = keys.value(QStringLiteral("AWAITCMDTERM")).trimmed().toUpper();
    if (!awaitTermText.isEmpty()) {
        const int v = awaitTermText.toInt(&ok);
        if (ok) {
            config->awaitCommandTermination = (v != 0);
        } else {
            config->awaitCommandTermination = (awaitTermText == QStringLiteral("TRUE")
                                               || awaitTermText == QStringLiteral("YES")
                                               || awaitTermText == QStringLiteral("ON"));
        }
    }
    const QString checkText = firstPresentKey(keys, "CHECKBITS", "CONTROLCHECKBITS").toUpper();
    if (!checkText.isEmpty()) {
        const int v = checkText.toInt(&ok, 0);
        if (ok && v >= 0 && v <= 3) {
            config->controlCheckBits = static_cast<quint8>(v & 0x03);
        } else if (checkText == QStringLiteral("NONE")) {
            config->controlCheckBits = 0x00;
        } else if (checkText == QStringLiteral("INTERLOCK")
                   || checkText == QStringLiteral("INTERLOCKCHECK")) {
            config->controlCheckBits = 0x01;
        } else if (checkText == QStringLiteral("SYNCHRO")
                   || checkText == QStringLiteral("SYNCHROCHECK")) {
            config->controlCheckBits = 0x02;
        } else if (checkText == QStringLiteral("BOTH") || checkText == QStringLiteral("ALL")) {
            config->controlCheckBits = 0x03;
        }
    }
}

void applyForwardKeys(const QHash<QString, QString>& keys, PortConfig* config)
{
    if (config == nullptr || keys.isEmpty()) {
        return;
    }
    applyIec104Keys(keys, &config->iec104);
    bool ok = false;
    if (keys.contains(QStringLiteral("SBFLAG"))) {
        const qint64 sb = keys.value(QStringLiteral("SBFLAG")).trimmed().toLongLong(&ok);
        if (ok) {
            config->forwardSubstituted = sb != 0;
        }
    }
    const QString reqSboText =
        firstPresentKey(keys, "REQUIRESWITCHSBO", "SWITCHSBO").toUpper();
    if (!reqSboText.isEmpty()) {
        const int v = reqSboText.toInt(&ok);
        if (ok) {
            config->forwardRequireSwitchSbo = (v != 0);
        } else {
            config->forwardRequireSwitchSbo = (reqSboText == QStringLiteral("TRUE")
                                               || reqSboText == QStringLiteral("YES")
                                               || reqSboText == QStringLiteral("ON"));
        }
    }
    if (keys.contains(QStringLiteral("COMMONADDRESS"))) {
        const int ca = keys.value(QStringLiteral("COMMONADDRESS")).trimmed().toInt(&ok);
        if (ok) {
            config->commonAddress = ca;
        }
    }
    if (keys.contains(QStringLiteral("PARANETPORT"))) {
        const int port = keys.value(QStringLiteral("PARANETPORT")).trimmed().toInt(&ok);
        if (ok) {
            config->port.net.PARANETPORT = port;
        }
    }
    if (keys.contains(QStringLiteral("PARANETADDR"))) {
        config->port.net.PARANETADDR = keys.value(QStringLiteral("PARANETADDR")).trimmed();
    }
    int nextYx = config->yxAddrBase;
    int nextYc = config->ycAddrBase;
    int nextYm = config->ymAddrBase;
    int nextYk = config->ykAddrBase;
    if (keys.contains(QStringLiteral("YXADDRBASE"))) {
        const int v = keys.value(QStringLiteral("YXADDRBASE")).trimmed().toInt(&ok);
        if (ok) {
            nextYx = v;
        }
    }
    if (keys.contains(QStringLiteral("YCADDRBASE"))) {
        const int v = keys.value(QStringLiteral("YCADDRBASE")).trimmed().toInt(&ok);
        if (ok) {
            nextYc = v;
        }
    }
    if (keys.contains(QStringLiteral("YMADDRBASE"))) {
        const int v = keys.value(QStringLiteral("YMADDRBASE")).trimmed().toInt(&ok);
        if (ok) {
            nextYm = v;
        }
    }
    if (keys.contains(QStringLiteral("YKADDRBASE"))) {
        const int v = keys.value(QStringLiteral("YKADDRBASE")).trimmed().toInt(&ok);
        if (ok) {
            nextYk = v;
        }
    }
    const int dYx = nextYx - config->yxAddrBase;
    const int dYc = nextYc - config->ycAddrBase;
    const int dYm = nextYm - config->ymAddrBase;
    const int dYk = nextYk - config->ykAddrBase;
    if (dYx != 0 || dYc != 0 || dYm != 0) {
        for (int i = 0; i < config->points.size(); ++i) {
            PointBinding& point = config->points[i];
            const int delta = point.role == protocol::RoleDigital
                                  ? dYx
                                  : (point.role == protocol::RoleAnalog ? dYc : dYm);
            point.pointId += delta;
        }
        config->yxAddrBase = nextYx;
        config->ycAddrBase = nextYc;
        config->ymAddrBase = nextYm;
    }
    if (dYk != 0) {
        for (int i = 0; i < config->controls.size(); ++i) {
            config->controls[i].pointId += dYk;
        }
        config->ykAddrBase = nextYk;
    }
}

IniPortSource::IniPortSource(const QString& path) : m_path(path) {}

bool IniPortSource::load(QVector<PortConfig>* ports, QString* error) const
{
    if (ports == nullptr) {
        return false;
    }
    if (!QFileInfo(m_path).exists()) {
        *error = QStringLiteral("找不到配置文件 %1").arg(m_path);
        return false;
    }
    QSettings settings(m_path, QSettings::IniFormat);
    settings.setIniCodec("UTF-8");
    QVector<PortConfig> result;
    const QStringList groups = settings.childGroups();
    for (int i = 0; i < groups.size(); ++i) {
        const QString& group = groups.at(i);
        if (!group.startsWith(QString::fromLatin1(kSectionPrefix))) {
            continue;
        }
        PortConfig config;
        if (!readSection(&settings, group, &config, error)) {
            return false;
        }
        result.append(config);
    }
    *ports = result;
    return true;
}

LocalKeyOverlaySource::LocalKeyOverlaySource(const PortConfigSource& inner, const QString& iniPath)
    : m_inner(inner),
      m_iniPath(iniPath)
{
}

bool LocalKeyOverlaySource::load(QVector<PortConfig>* ports, QString* error) const
{
    QVector<PortConfig> forwards;
    return loadChannels(ports, &forwards, error);
}

bool LocalKeyOverlaySource::loadWfTables(wf::WfTables* tables, QString* error) const
{
    return m_inner.loadWfTables(tables, error);
}

QStringList LocalKeyOverlaySource::watchedTables() const
{
    return m_inner.watchedTables();
}

QStringList LocalKeyOverlaySource::wfOnlyTables() const
{
    return m_inner.wfOnlyTables();
}

QString LocalKeyOverlaySource::databaseIniPath() const
{
    return m_inner.databaseIniPath();
}

bool LocalKeyOverlaySource::loadChannels(QVector<PortConfig>* ports, QVector<PortConfig>* forwards,
                                         QString* error) const
{
    if (!m_inner.loadChannels(ports, forwards, error)) {
        return false;
    }
    if (m_iniPath.isEmpty() || !QFileInfo(m_iniPath).exists()) {
        return true;
    }
    QSettings settings(m_iniPath, QSettings::IniFormat);
    settings.setIniCodec("UTF-8");
    const QStringList groups = settings.childGroups();
    for (int i = 0; i < ports->size(); ++i) {
        PortConfig& config = (*ports)[i];
        QStringList candidateGroups;
        if (config.port.PORTID < 0 && config.port.PORTLOGICID > 0) {
            // 同物理口第 2..N 台 61850 装置合成负 PORTID：先继承所属物理口段，再叠加装置专属段。
            candidateGroups.append(QString::fromLatin1(kSectionPrefix)
                                   + QString::number(static_cast<qlonglong>(config.port.PORTLOGICID)));
        }
        candidateGroups.append(QString::fromLatin1(kSectionPrefix)
                               + QString::number(static_cast<qlonglong>(config.port.PORTID)));
        if (config.kind == PortKind::Iec61850 && config.iec61850.unitId > 0) {
            candidateGroups.append(QStringLiteral("UNIT61850.")
                                   + QString::number(static_cast<qlonglong>(config.iec61850.unitId)));
        }
        for (int g = 0; g < candidateGroups.size(); ++g) {
            const QString& group = candidateGroups.at(g);
            if (!groups.contains(group)) {
                continue;
            }
            settings.beginGroup(group);
            const QString devA = readText(settings, "DEVICENAME");
            if (!devA.isEmpty()) {
                config.deviceName = devA;
            }
            const QString devB = readText(settings, "DEVICENAMEB");
            if (!devB.isEmpty()) {
                config.deviceNameB = devB;
            }
            readIec104Options(settings, &config.iec104);
            readModbusTimeout(settings, &config);
            readControlSchedulerOptions(settings, &config);
            readModbusIniRules(settings, &config, nullptr);
            readIec61850Options(settings, &config.iec61850);
            settings.endGroup();
        }
    }
    for (int i = 0; i < forwards->size(); ++i) {
        PortConfig& config = (*forwards)[i];
        const QString group = QString::fromLatin1(kHostSectionPrefix)
                              + QString::number(static_cast<qlonglong>(config.hostId));
        if (!groups.contains(group)) {
            continue;
        }
        settings.beginGroup(group);
        readHostKeys(settings, &config);
        settings.endGroup();
    }
    return true;
}

}  // namespace front
}  // namespace arp
