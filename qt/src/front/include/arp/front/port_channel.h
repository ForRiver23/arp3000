#ifndef ARP_FRONT_PORT_CHANNEL_H
#define ARP_FRONT_PORT_CHANNEL_H

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QVector>

#include "arp/front/export.h"
#include "arp/front/control_scheduler.h"
#include "arp/front/port_config.h"
#include "arp/protocol/modbus_types.h"
#include "arp/rtdb/rtdb_mng.h"

class QTimer;

namespace arp {
namespace protocol {
struct YxFieldWrite;
}

namespace front {

class ByteTransport;
class ControlAuditLog;
class RtdbSink;
class SessionDriver;

// 点索引复合键：(装置地址, 角色, 点号)，消除单端口多装置同点号串点。
struct PointAddrKey {
    int deviceAddress;
    int role;
    int pointId;

    PointAddrKey()
        : deviceAddress(-1), role(0), pointId(0)
    {
    }
    PointAddrKey(int addr, int r, int pid)
        : deviceAddress(addr), role(r), pointId(pid)
    {
    }
    bool operator==(const PointAddrKey& other) const
    {
        return deviceAddress == other.deviceAddress && role == other.role
               && pointId == other.pointId;
    }
};

inline uint qHash(const PointAddrKey& key, uint seed = 0)
{
    uint h = seed;
    h ^= static_cast<uint>(key.deviceAddress) * 2654435761u;
    h ^= (static_cast<uint>(key.role) * 2246822519u) + 0x9e3779b9u + (h << 6) + (h >> 2);
    h ^= (static_cast<uint>(key.pointId) * 3266489917u) + 0x9e3779b9u + (h << 6) + (h >> 2);
    return h;
}

// Modbus 连续地址块读计划：同从站、同功能码且严格连续的点合并为一次读请求；
// 当装置配置了保留参数模型（YC/YX/YM）时，按模型拆分后的段生成 ModelYc/ModelYx/ModelYm 块。
struct ARP_FRONT_IO_EXPORT ModbusReadBlock {
    enum SegmentMode {
        LegacyBlock = 0,
        ModelYc = 1,
        ModelYx = 2,
        ModelYm = 3
    };

    quint8 slaveAddress;
    int function;
    protocol::PointRole role;
    quint16 startChannel;
    quint16 quantity;
    qint64 requestSignalId;
    SegmentMode segmentMode;
    protocol::ModbusYcSegment ycSegment;
    protocol::ModbusYxSegment yxSegment;
    protocol::ModbusYmSegment ymSegment;
    QVector<PointBinding> points;

    ModbusReadBlock()
        : slaveAddress(0)
        , function(0)
        , role(protocol::RoleNone)
        , startChannel(0)
        , quantity(0)
        , requestSignalId(0)
        , segmentMode(LegacyBlock)
        , ycSegment()
        , yxSegment()
        , ymSegment()
        , points()
    {
    }
};

// Modbus 下行控制/遥调计划（支持单步直接写 FC05/FC06/FC16，以及 YKB/YTB 两步 FC03 读-改-写）。
struct ARP_FRONT_IO_EXPORT ModbusControlPlan {
    enum Stage {
        StageNone = 0,
        StageWrite = 1,
        StageRmwRead = 2
    };

    Stage stage;
    quint8 slaveAddress;
    qint64 ctrlSignalId;
    int targetKind;
    int controlStep;
    protocol::ModbusRequest request;
    quint8 rmwWriteFunction;
    quint16 rmwTargetAddr;
    quint16 rmwRegCount;
    quint16 rmwBitOffset;
    quint8 rmwBitWidth;
    quint16 rmwFieldValue;

    ModbusControlPlan()
        : stage(StageNone)
        , slaveAddress(0)
        , ctrlSignalId(0)
        , targetKind(0)
        , controlStep(0)
        , request()
        , rmwWriteFunction(6)
        , rmwTargetAddr(0)
        , rmwRegCount(1)
        , rmwBitOffset(0)
        , rmwBitWidth(1)
        , rmwFieldValue(0)
    {
    }
};

const qint64 kModbusTimeSyncSignalId = -1;

// 一个端口的通道：按端口配置建 A/B 两侧的 TCP 传输，建会话和驱动，并把驱动的结果写实时库。
// 双网时一侧断开由会话切到另一侧，并写日志。所有侧都断开、或会话重试耗尽时，
// 丢弃旧会话、重建一个新会话（序号复位），传输继续按重连间隔重连。
// 子类负责具体规约：建会话和驱动（buildSession），释放会话（destroySession），链路建立后的动作（onLinkUp）。
// 通讯中断（会话超时或重试耗尽、所有侧断开、正向接收方太久收不到帧）时，本端口全部点的品质置 IV、值保持，
// 一次中断只置一次；链路恢复后由总召唤、轮询写回有效值。界面的「通讯中断」显示靠这个品质。
class ARP_FRONT_IO_EXPORT PortChannel : public QObject {
    Q_OBJECT
public:
    PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~PortChannel();

    // 建传输和会话，然后启动。只检查配置和传输，网络连接在后台进行。
    // preserveHotImage 为真（双机热备升主）：保留同步来的有效断面，仅在宽限期后仍未建链时才置无效。
    bool start(QString* error, bool preserveHotImage = false);
    // invalidateOnStop 为真时把本端口点置无效；热备降备待命时传 false，避免自污断面。
    void stop(bool invalidateOnStop = true);

    const PortConfig& config() const;
    // 驱动报告的链路状态（protocol::LinkState 的原始值）。未启动时为 LinkStateDown。
    int linkState() const;
    // 会话被重建的次数，自检用。
    int rebuildCount() const;
    // 网侧 A 或 B 的通断：-1 本端口没有这一侧，0 断开，1 连上。
    int netSideState(int netSide) const;
    // 指定网侧的对端地址（网口为 ip:port，串口/CAN 为设备名），供控制取证与报文监视附注。
    QString peerEndpointForSide(int netSide) const;
    // 挂接控制原始报文不可变审计落盘器（不归本类所有）；未设置时不写磁盘。
    void setAuditLog(ControlAuditLog* log);

    // 测试用：替换 A、B 两侧的传输（如内存传输），必须在 start 之前调用。
    void setTransports(ByteTransport* sideA, ByteTransport* sideB);

    // 处理一条遥控/遥设命令（Lane M，P0 优先，通道忙时排队不拒，仅超上限或不支持类型时拒绝）。
    // 返回 false 表示本端口不支持这种遥控类型，调用方记日志。
    virtual bool handleCommand(const ControlBinding& binding, const rtdb::CommandValue& command);
    // 投递一条自动遥调邮箱请求（Lane A，P1/P2 按目标最新值覆盖，回执只写邮箱响应半区，不写遥控结果队列）。
    bool offerAutoSetpoint(int mailboxSlot,
                           const ControlBinding& binding,
                           const rtdb::AutoSetpointRequest& req,
                           quint32 activeEpoch);
    // 按遥控信号号查绑定（缺省 targetKind=0，RTCONTROL），找不到返回 nullptr。
    const ControlBinding* findControl(qint64 ctrlSignalId) const;
    // 按 (targetKind, id) 查绑定（0=RTCONTROL，1=ARPSET），找不到返回 nullptr。
    const ControlBinding* findControl(int targetKind, qint64 id) const;
    // 访问端口控制调度器（供自检与诊断读取排队深度、覆盖次数等状态）。
    const ControlScheduler& controlScheduler() const;

signals:
    // 一次遥控操作的结果：controlStep 为 arp::scada::control_phase::Selected 等，result 为 arp::scada::control_result 之一，同时写入遥控结果队列。
    void controlFinished(qint64 ctrlSignalId, int controlStep, int result);
    // 驱动收发的字节，原样转出（见 SessionDriver::trafficObserved）。会话重建后照样转出。
    void trafficObserved(bool sent, int netSide, const QByteArray& bytes);
    // 链路状态变了（protocol::LinkState 的原始值，与 linkState() 一致）。会话重建后新会话的状态也发一次。
    void linkStateChanged(int state);

protected:
    // 建会话和驱动，设置 m_driver。失败返回 false。
    virtual bool buildSession() = 0;
    // 释放子类持有的会话对象。调用时驱动已经删除。
    virtual void destroySession() = 0;
    // 链路变为 Up 时调用，例如 IEC 104 在这里发总召唤。
    virtual void onLinkUp();
    // 驱动链路状态变化时调用（先于 onLinkUp / 置无效），子类可清理跨网失效的遥控选择态。
    virtual void onLinkStateChanged(int state);
    // 驱动报 LinkStateTimeout 时调用；返回 true 表示子类已处理（如多从站共总线单机超时隔离），
    // 跳过整口置 IV 与重建会话；默认返回 false 按整口中断处理。
    virtual bool handleLinkTimeout();
    // 通道停止时调用（在驱动停止后），子类可在此落盘持久化状态（如 61850 EntryID）。
    virtual void onStopping();
    // 端口级控制调度器挂钩：子类只需实现单条命令的支持判定、忙态判定与发送逻辑。
    virtual bool supportsCommand(const ControlBinding& binding,
                                 const rtdb::CommandValue& command) const;
    virtual bool isControlBusy() const;
    virtual bool startScheduledCommand(const ScheduledCommand& item);
    // 轮询公平挂钩：总线型轮询通道（Modbus TCP/RTU）覆盖以在连续发令达到 CTRLBURST 时插入 1 次轮询。
    virtual bool isPollDueForScheduler() const;
    virtual void runScheduledPoll();

    const PortConfig& portConfig() const;
    ByteTransport* transport(int netSide) const;
    // 网口：配置要求双网，并且 A、B 两侧的地址都有。串口：配置要求双网，并且给出了 B 侧设备名。
    bool dualRequested() const;
    // IEC 104 网口配了正向隔离（ISOLATION=FORWARD）：本端是只收的接收方，监听而不连出。
    bool forwardReceiver() const;
    RtdbSink* sink() const;
    const PointBinding* findPoint(protocol::PointRole role, int pointId) const;
    // 按（装置地址，角色，点号）查找绑定；优先精确匹配装置地址，找不到时仅回退未指定装置地址的点。
    const PointBinding* findPoint(int deviceAddress, protocol::PointRole role, int pointId) const;
    QString name() const;
    void reportControl(qint64 ctrlSignalId, int controlStep, int result);
    void reportControl(int targetKind, qint64 ctrlSignalId, int controlStep, int result,
                       const QString& peerEndpoint = QString(),
                       const QByteArray& txFrame = QByteArray(),
                       const QByteArray& rxFrame = QByteArray(),
                       qint64 requestId = 0);
    // 子类完成当前调度中的控制/遥调时调用：自动路由至 Lane M（controlFinished + kQueueControlResult）
    // 或 Lane A（仅写自动遥调邮箱响应半区），并驱动下一条排队命令出队。
    void completeActiveControl(int result);
    void clearQueuedControls(int autoClearState);
    void notePollForScheduler();
    void scheduleControlPump();
    ControlScheduler& scheduler();
    bool hasActiveScheduledControl() const;
    const ScheduledCommand& activeScheduledControl() const;
    // 把一个点的品质置无效（值保持），子类用于单点的失败，如 Modbus 的异常应答。
    void markPointInvalid(const PointBinding& point);
    // 多从站共总线单机超时隔离：仅将指定装置地址名下的非状态遥信点置无效，不影响同口其余装置。
    void invalidateDevicePoints(int deviceAddress, const QString& why);
    // 某台从站重新应答后清除其离线置无效标记。
    void markDeviceOnline(int deviceAddress);
    // 同一个 key（信号号；端口级的消息用 0）每分钟最多记一条错误日志，压下的条数并在下一条里。
    void logThrottled(qint64 key, const QString& text);
    // 轮询得到的遥信（Modbus）：值或品质与本通道上次写的相同就不写，变了才写断面并入遥信队列，
    // 与 IEC 104 只在变位时上送一致；以前每轮都入队（用户 2026-11-23「修modebus」）。
    // 点被置无效（单点或整端口）后，下一次有效值一定写。
    void writePolledDigital(qint64 yxSignalId, double value, qint64 timeMs);
    // Modbus 读请求的应答（成功、异常应答、格式不对）写实时库。失败只把这一个点置无效，
    // 不影响同端口的其他点，日志带端口、信号号、点号、功能码、地址，同一个点每分钟最多一条
    // （用户 2026-11-23「修modebus」）。
    void applyModbusRead(const protocol::ModbusMessage& message);
    // Modbus 连续地址块构建、拆分与解码（支持保留参数 YC/YX/YM 全类型及连续点块读）。
    static QVector<ModbusReadBlock> buildModbusReadBlocks(const PortConfig& config);
    static QVector<ModbusReadBlock> splitModbusReadBlock(const ModbusReadBlock& block,
                                                         const PortConfig& config);
    static bool buildModbusBlockRequest(const ModbusReadBlock& block, bool allowExtendedUnitId,
                                        protocol::ModbusRequest* outRequest);
    // 处理块读应答；若多点块收到装置异常应答，返回 false 提示调用方降级为逐点轮询。
    bool applyModbusBlockRead(const ModbusReadBlock& block, const protocol::ModbusMessage& message);
    // 生成 Modbus 下行控制或 RMW 第一步读请求；返回 false 表示本绑定不支持该 CONTROLTYPE。
    bool prepareModbusControl(const ControlBinding& binding, const rtdb::CommandValue& command,
                              bool allowExtendedUnitId, ModbusControlPlan* outPlan,
                              bool* outImmediateSuccess);
    static bool completeModbusRmwPlan(const protocol::ModbusMessage& readReply,
                                      bool allowExtendedUnitId, ModbusControlPlan* plan);
    static int effectiveModbusCsPeriodMs(const PortConfig& config);
    static bool buildModbusTimeSyncRequest(quint8 slaveAddress,
                                           const protocol::ModbusTimeSyncRule& rule,
                                           const QDateTime& nowLocal, bool allowExtendedUnitId,
                                           protocol::ModbusRequest* outRequest);

    SessionDriver* m_driver;

private slots:
    void onDriverLinkState(int state);
    void onDriverSideChanged(int netSide, bool up);
    void onDriverSessionError(int error);
    void onDriverTransportError(int netSide, const QString& text);
    void onDriverTransportDisconnected();
    void onDriverYxWrites(const QVector<arp::protocol::YxFieldWrite>& writes);
    void rebuildSession();
    void onHotGraceTimeout();
    void pumpControlScheduler();
    void onControlTraffic(bool sent, int netSide, const QByteArray& bytes);

private:
    bool createTransports(QString* error);
    void connectDriver();
    void scheduleRebuild();
    void writeAutoAck(const AutoAckNotice& notice);
    void recordAudit(const QString& event, const ScheduledCommand& cmd, int netSide,
                     const QByteArray& frame, int resultCode, const QString& note);
    quint32 activeRoleEpoch() const;
    // 端口下的遥测、遥信、遥脉点全部置无效（值保持），why 写进日志。已经置过、还没恢复的不重复写。
    void invalidatePoints(const QString& why);
    void collectStatusYxIds(const protocol::DualNetBinding& binding);
    void writeStatusYxIfChanged(qint64 signalId, int value, int status, qint64 timeMs);
    void writeInitialDualNetDown();
    void pointReadFailed(const PointBinding& point, const QString& detail);
    void pointReadOk(const PointBinding& point);

    struct LogThrottle {
        qint64 lastMs;
        int suppressed;

        LogThrottle() : lastMs(0), suppressed(0) {}
    };

    PortConfig m_config;
    // 按（角色，点号）及（装置地址，角色，点号）查绑定的下标。总召唤一次上千个信息体，逐个线性查找太慢。
    QHash<qint64, int> m_pointIndex;
    QHash<PointAddrKey, int> m_addrPointIndex;
    // 按 (targetKind, signalId) 查绑定下标，消除 RTCONTROL 与 ARPSET 撞号。
    QHash<ControlKey, int> m_controlIndex;
    ControlScheduler m_scheduler;
    bool m_hasActiveControl;
    ScheduledCommand m_activeControl;
    bool m_pumpScheduled;
    // 前置本地维护的通道/网卡状态遥信集合（AYXID/BYXID/USING/CARD1/2），断链置 IV 时豁免，
    // 保证双网全断时主接线图按有效 0 值渲染红框「中断」而非白框「数据无效」。
    QSet<qint64> m_statusYxIds;
    // 上一次写入实时库的通道/网卡状态遥信值，用于抑制重复写队列。
    QHash<qint64, int> m_lastStatusYx;
    // 多从站共总线场景下已单独置无效的装置地址集合。
    QSet<int> m_invalidDevices;
    RtdbSink* m_sink;
    ByteTransport* m_transports[2];
    bool m_running;
    bool m_rebuildPending;
    int m_rebuilds;
    // 链路曾经建立过（之后变成断开才算中断），本次中断已经把点置了无效。
    bool m_linkWasUp;
    bool m_pointsInvalid;
    bool m_hotGraceExtended;
    // 热备升主宽限期定时器：有效断面同步完后升主，在宽限期内建链成功不刷 IV。
    QTimer* m_hotGraceTimer;
    // 轮询遥信本通道上次写入的有效值（YXSIGNALID → 值），只有值或品质变了才入队。
    QHash<qint64, double> m_polledDigital;
    // 正在读失败、已单独置了无效的点（按角色和点号的键）。
    QHash<qint64, int> m_failedPoints;
    QHash<qint64, LogThrottle> m_logThrottle;
    ControlAuditLog* m_auditLog;
    int m_activeNetSide;
    QByteArray m_activeTxFrame;
    QByteArray m_activeRxFrame;
};

}  // namespace front
}  // namespace arp

#endif
