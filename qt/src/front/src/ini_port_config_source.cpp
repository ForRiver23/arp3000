#include "arp/front/ini_port_config_source.h"

#include <QtCore/QFileInfo>
#include <QtCore/QSettings>
#include <QtCore/QStringList>

namespace arp {
namespace front {

namespace {

const char kSectionPrefix[] = "CFGCOMMPORT.";
const char kDispatchSectionPrefix[] = "CFGDIAODU.";
const char kYxPrefix[] = "YX.";
const char kYcPrefix[] = "YC.";
const char kYkPrefix[] = "YK.";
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
    serial.PARAASYNSTOPBIT = static_cast<int>(readInt(settings, "PARAASYNSTOPBIT", 1));
    serial.PARAASYNCHECKBIT = static_cast<int>(readInt(settings, "PARAASYNCHECKBIT", 0));
    config->deviceName = readText(settings, "DEVICENAME");
    config->deviceNameB = readText(settings, "DEVICENAMEB");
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

// IEC 104 的本机键。取值不认识时按缺省，并不报错：这些键都有安全的缺省。
void readIec104Options(const QSettings& settings, Iec104Options* options)
{
    const QString isolation = readText(settings, "ISOLATION").trimmed().toUpper();
    options->isolation =
        isolation == QStringLiteral("FORWARD") ? Isolation::Forward : Isolation::None;
    options->giPeriodSec = static_cast<int>(readInt(settings, "GIPERIOD", -1));
    options->ciPeriodSec = static_cast<int>(readInt(settings, "CIPERIOD", -1));
    options->csPeriodSec = static_cast<int>(readInt(settings, "CSPERIOD", -1));
    options->qcc = static_cast<int>(readInt(settings, "QCC", 5)) & 0xFF;
    options->cp56Local =
        readText(settings, "CP56TIMEBASE").trimmed().toUpper() == QStringLiteral("LOCAL");
    const qint64 timeout = readInt(settings, "ONEWAYTIMEOUT", 180);
    options->oneWayTimeoutSec = timeout > 0 ? static_cast<int>(timeout) : 180;
}

// 调度转发通道段 [CFGDIAODU.<DIAODUID>] 的本机键。有键才覆盖库里装配出的值。
void readDispatchKeys(const QSettings& settings, PortConfig* config)
{
    readIec104Options(settings, &config->iec104);
    config->forwardSubstituted = readInt(settings, "SBFLAG", 1) != 0;
    if (settings.contains(QStringLiteral("COMMONADDRESS"))) {
        config->commonAddress = static_cast<int>(readInt(settings, "COMMONADDRESS", 1));
    }
    if (settings.contains(QStringLiteral("PARANETPORT"))) {
        config->port.net.PARANETPORT = static_cast<int>(readInt(settings, "PARANETPORT", 0));
    }
    if (settings.contains(QStringLiteral("PARANETADDR"))) {
        config->port.net.PARANETADDR = readText(settings, "PARANETADDR");
    }
    const qint64 yxBase = readInt(settings, "YXADDRBASE", 0);
    const qint64 ycBase = readInt(settings, "YCADDRBASE", 0);
    const qint64 ymBase = readInt(settings, "YMADDRBASE", 0);
    const qint64 ykBase = readInt(settings, "YKADDRBASE", 0);
    for (int i = 0; i < config->points.size(); ++i) {
        PointBinding& point = config->points[i];
        const qint64 base = point.role == protocol::RoleDigital
                                ? yxBase
                                : (point.role == protocol::RoleAnalog ? ycBase : ymBase);
        point.pointId = static_cast<int>(point.pointId + base);
    }
    for (int i = 0; i < config->controls.size(); ++i) {
        config->controls[i].pointId = static_cast<int>(config->controls[i].pointId + ykBase);
    }
}

// 读一个端口段。段内键名即列名，缺省值取 CFGCOMMPORT 常见取值。
bool readSection(QSettings* settings, const QString& group, PortConfig* config, QString* error)
{
    settings->beginGroup(group);
    protocol::CommPortLink& port = config->port;
    port.PORTID = readInt(*settings, "PORTID", 0);
    port.PORTPROTOCOLID = readInt(*settings, "PORTPROTOCOLID", 0);
    port.PORTTYPE = static_cast<int>(readInt(*settings, "PORTTYPE", 2));
    port.IFOPENED = static_cast<int>(readInt(*settings, "IFOPENED", 1));
    port.MAINSLAVE = static_cast<int>(readInt(*settings, "MAINSLAVE", 0));
    port.POLLINGINTV = static_cast<int>(readInt(*settings, "POLLINGINTV", 1000));
    port.IDLEINTV = static_cast<int>(readInt(*settings, "IDLEINTV", 0));
    port.PORTLOGICID = readInt(*settings, "PORTLOGICID", port.PORTID);
    port.NODEALIAID = readInt(*settings, "NODEALIAID", 0);
    port.SITEID = readInt(*settings, "SITEID", 0);
    port.PORTINSECTID = static_cast<int>(readInt(*settings, "PORTINSECTID", 0));
    port.SLAVEPORTINSECTID = static_cast<int>(readInt(*settings, "SLAVEPORTINSECTID", 0));
    port.PORTUSAGE = static_cast<int>(readInt(*settings, "PORTUSAGE", 0));
    readNet(*settings, config);
    readSerial(*settings, config);
    readDualNet(*settings, config);
    config->commonAddress = static_cast<int>(readInt(*settings, "COMMONADDRESS", 1));
    config->slaveAddress = static_cast<int>(readInt(*settings, "SLAVEADDRESS", 1));
    config->kind = portKindOf(port.PORTPROTOCOLID);
    readIec104Options(*settings, &config->iec104);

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

IniPortConfigSource::IniPortConfigSource(const QString& path) : m_path(path) {}

bool IniPortConfigSource::load(QVector<PortConfig>* ports, QString* error) const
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
        const QString group = QString::fromLatin1(kSectionPrefix)
                              + QString::number(static_cast<qlonglong>(config.port.PORTID));
        if (!groups.contains(group)) {
            continue;
        }
        settings.beginGroup(group);
        readIec104Options(settings, &config.iec104);
        settings.endGroup();
    }
    for (int i = 0; i < forwards->size(); ++i) {
        PortConfig& config = (*forwards)[i];
        const QString group = QString::fromLatin1(kDispatchSectionPrefix)
                              + QString::number(static_cast<qlonglong>(config.DIAODUID));
        if (!groups.contains(group)) {
            continue;
        }
        settings.beginGroup(group);
        readDispatchKeys(settings, &config);
        settings.endGroup();
    }
    return true;
}

}  // namespace front
}  // namespace arp
