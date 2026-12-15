#ifndef ARP_WF_WF_HOST_PROTOCOL_H
#define ARP_WF_WF_HOST_PROTOCOL_H

#include "arp/wf/export.h"

#include "arp/wf/device_driver.h"

#include <QByteArray>
#include <QList>
#include <QTimer>
#include <QtGlobal>

namespace arp {
namespace front {
class ByteTransport;
}

namespace wf {

class StateView;
class WfConfig;

// 独立五防主机标准帧类型（帧格式：0xEB 0x90 | ver(1) | type(1) | len(2 BE) | payload(len) | crc16(2 BE)）。
enum class WfFrameType : quint8 {
    AllDigitalSync = 0x01,  // SCADA -> 五防主机：全遥信对位（按 WFSIGMAP 顺序）
    CosSync = 0x02,         // SCADA -> 五防主机：单条遥信变位推送
    InterlockQuery = 0x03,  // SCADA -> 五防主机：遥控/操作票步骤解锁问询
    Heartbeat = 0x04,       // 双向心跳保活
    InterlockReply = 0x83,  // 五防主机 -> SCADA：解锁应答
    HeartbeatAck = 0x84     // 心跳应答
};

// 按 WFSIGMAP 组织的一条对位遥信状态。
struct WfMappedDigital {
    qint64 WFKEY = 0;
    qint64 SEQNUM = 0;
    bool closed = false;
    bool usable = false;
};

struct WfRawFrame {
    quint8 version = 1;
    WfFrameType type = WfFrameType::Heartbeat;
    QByteArray payload;
};

// 标准 Modbus CRC-16（多项式 0xA001，初值 0xFFFF），独立五防主机与电脑钥匙帧共用。
ARP_WF_EXPORT quint16 wfCrc16Modbus(const char *data, int length);

// 编解码工具：支持全遥信对位、变位推送、解锁问询/应答、心跳与粘包/半包/坏 CRC 容错拆帧。
class ARP_WF_EXPORT StandardWfCodec {
public:
    static const int kMaxPayloadBytes = 60000;
    static const int kMaxDigitalsPerSyncFrame = 3000;

    static QByteArray wrapFrame(WfFrameType type, const QByteArray &payload);

    static QByteArray encodeAllDigitalSync(const QList<WfMappedDigital> &points);
    static QList<QByteArray> encodeAllDigitalSyncFrames(const QList<WfMappedDigital> &points);
    static bool decodeAllDigitalSync(const QByteArray &payload, QList<WfMappedDigital> *out);

    static QByteArray encodeCosSync(const WfMappedDigital &point);
    static bool decodeCosSync(const QByteArray &payload, WfMappedDigital *out);

    static QByteArray encodeInterlockQuery(const DeviceRequest &request);
    static bool decodeInterlockQuery(const QByteArray &payload, DeviceRequest *out);

    static QByteArray encodeInterlockReply(const DeviceAnswer &answer);
    static bool decodeInterlockReply(const QByteArray &payload, DeviceAnswer *out);

    static QByteArray encodeHeartbeat(quint32 seq);
    static bool decodeHeartbeat(const QByteArray &payload, quint32 *seq);
};

// 字节流拆帧器：抗粘包、半包、前导噪声与 CRC 损坏帧。
class ARP_WF_EXPORT WfFrameStream {
public:
    WfFrameStream();

    void clear();
    QList<WfRawFrame> feed(const QByteArray &bytes);
    quint64 badCrcCount() const { return m_badCrcCount; }

private:
    QByteArray m_buffer;
    quint64 m_badCrcCount;
};

// 面向生产的标准独立五防主机驱动（支持串口、TCP 与 A/B 双网口 DualDeviceTransport）：
//  - 实现 DeviceDriver 接入 DeviceChecker；
//  - 额外提供按 WFSIGMAP 全遥信对位推送与 COS 变位实时推送；
//  - 内置周期心跳与 CRC-16 帧校验。
class ARP_WF_EXPORT StandardWfDeviceDriver : public DeviceDriver {
    Q_OBJECT
public:
    // transport 归本驱动所有（setParent(this)）。
    explicit StandardWfDeviceDriver(front::ByteTransport *transport, QObject *parent = nullptr);
    ~StandardWfDeviceDriver() override;

    void setHeartbeatIntervalMs(int ms);
    // 心跳接收静默超时（毫秒；<=0 时缺省按 3 倍心跳周期；两者均 <=0 时关闭超时断链）。
    void setHeartbeatTimeoutMs(int ms);
    int heartbeatTimeoutMs() const { return m_heartbeatTimeoutMs; }
    quint64 badCrcFrames() const { return m_stream.badCrcCount(); }

    void start() override;
    void stop() override;
    bool isConnected() const override;
    bool send(const DeviceRequest &request) override;

    // 按 WFSIGMAP 组装并推送全遥信对位帧（连上五防主机或定时校核时调用；超单帧上限时自动安全分片）。
    bool sendAllDigitals(const WfConfig &config, const StateView &view);
    // 推送单条遥信变位帧。
    bool sendCosChange(const WfMappedDigital &point);

signals:
    void heartbeatAcked(quint32 seq);

private:
    void onBytes(const QByteArray &bytes);
    void sendHeartbeat();
    void onHeartbeatTimeout();
    void restartHeartbeatTimeout();
    int effectiveHeartbeatTimeoutMs() const;

    front::ByteTransport *m_transport;
    WfFrameStream m_stream;
    QTimer m_heartbeatTimer;
    QTimer m_heartbeatTimeoutTimer;
    int m_heartbeatIntervalMs;
    int m_heartbeatTimeoutMs;
    quint32 m_heartbeatSeq;
    bool m_started;
};

}  // namespace wf
}  // namespace arp

#endif
