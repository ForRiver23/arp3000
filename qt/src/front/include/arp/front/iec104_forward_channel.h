#ifndef ARP_FRONT_IEC104_FORWARD_CHANNEL_H
#define ARP_FRONT_IEC104_FORWARD_CHANNEL_H

#include "arp/front/export.h"
#include "arp/front/port_config.h"
#include "arp/protocol/iec104_slave_session.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtCore/QVector>
#include <QtNetwork/QTcpServer>

#include <cstdint>
#include <vector>

class QHostAddress;
class QTcpSocket;

namespace arp {
namespace protocol {
class Iec104SlaveSession;
}  // namespace protocol

namespace wf {
class Checker;
class StateView;
struct CheckResult;
}  // namespace wf

namespace front {

class ControlAuditLog;

// 调度转发：IEC 60870-5-104 子站（服务端）。监听 PARANETPORT，
// 每个主站连接一个生产子站会话（多主站各自独立）。
// 点的号是转发表的序号 DDSEQID（PointBinding.pointId），信号号是断面的遥测、遥信号。
// 遥测按点的上送形式（短浮点、归一化、标度化）与比例编码，品质取断面 STATUS 的 IV、NT、SB、BL、OV，
// 编码与品质的约定见 dispatch_convention.h；配置不带置数标识（forwardSubstituted 为假）时去掉 SB。
// 站召唤回断面全部点（按类型分组、地址连续的用 SQ=1 压缩）；转发表没有分组，组召唤否定确认。
// 断面值或品质变化后对已启动的连接以 COT 3 上送，一次扫描里的变化合成多信息体 ASDU。
// 每条连接按扫描周期驱动会话的 t1/t2/t3 与发送队列；
// 会话判连接坏了（t1 超时、序号错）就断开，主站重连后从新会话开始。
// 主站的遥控（单命令、双命令，含带时标的）按 DDSEQID 找到遥控信号（ControlBinding），
// 选择、执行先经五防入口（setWf，用户 2026-11-14 定：调度转发下来的遥控要经五防）：
// 是否允许下发按 arp_wf 的统一规则（五防闭锁 WFLOCK 是总开关，见 wf_convention.h）：
// 不允许的不写命令，直接否定确认（P/N=1），原因写日志；允许的照实带五防结果、
// 操作人「调度：通道名」写进实时库命令队列。撤销不经五防，直接写。
// 命令都带来源（实时库布局 13）：调度、挂接端口 PORTID、对上通道 CFGHOST.ID（hostId）、通道名；
// 远方/就地由 scada 按来源判（就地位置时拒调度来的命令），拒绝照样走下面的否定流程。
// 之后由 scada 与前置的既有流程处理：选择和撤销等设备结果后确认（撤销回 COT 9），
// 执行写入即确认、结果到达后激活终止。scada 拒绝的（结果队列里 scada 写的结论，只读游标读，不出队）
// 立即回否定：选择、撤销回否定确认，执行回否定的激活终止。
// 设点三种和步调节按 scada 的 control_type 约定写进命令队列（越界否定）；位串命令否定；
// 点号不认识回 COT 47。电能召唤读转发表里的累计量点（RTPOWER）应答。
// 对时否定确认（本端不改系统时钟）。SOE 转发点的变位经 SOE 队列带时标上送。
// 正向隔离（ISOLATION=FORWARD）时本端是只发的发送方：不监听，作为客户端连 PARANETADDR:PARANETPORT
// （隔离装置内侧映射地址），断开后按间隔重连；连上立即送一轮总召数据（激活确认、COT 20、激活终止），
// 之后每 GIPERIOD 一轮，变化和 SOE 照常上送；不等 STARTDT 和确认，收到的字节丢弃。
class ARP_FRONT_IO_EXPORT Iec104ForwardChannel : public QObject {
    Q_OBJECT
public:
    Iec104ForwardChannel(const PortConfig& config, rtdb::RtdbMng* db, QObject* parent = nullptr);
    virtual ~Iec104ForwardChannel();

    // 开始监听。PARANETPORT 为 0 时由系统选端口，实际端口用 listenPort 取得。
    bool start(QString* error);
    void stop();
    quint16 listenPort() const;
    // 当前连着的主站数。
    int connectionCount() const;
    // 当前转发通道链路状态（供报文监视上报通断：任一主站 STARTDT 后为 LinkStateUp）。
    int linkState() const;
    const PortConfig& config() const;

    // 调度遥控的五防入口：checker 一般是 arp_wf 的 Gate，view 是实时库断面，都不归本类所有。
    // FrontRuntime 总会设上；没设时（单独测通道）不经五防，命令的五防结果记「未经五防」。
    void setWf(wf::Checker* checker, const wf::StateView* view);
    // 控制类原始报文不可变审计落盘器（不归本类所有）；未设置时不写磁盘。
    void setAuditLog(ControlAuditLog* log);
    // 调度遥控命令里的操作人：「调度：」加调度通道名（挂接端口的 PORTNAME，没有时用调度通道号）。
    QString operatorName() const;
    // 命令里的来源名称：调度通道名（同上，不带「调度：」）。
    QString sourceName() const;

signals:
    void trafficObserved(bool sent, int netSide, const QByteArray& bytes);
    // 带主站对端地址（IP:Port）的报文观察信号，供报文监视页与审计展示来源。
    void peerTrafficObserved(bool sent, int netSide, const QByteArray& bytes,
                             const QString& peerEndpoint);
    void linkStateChanged(int state);

private slots:
    void onNewConnection();
    void onClientConnected();
    void onClientError();
    void onReconnectTimer();
    void onSocketReadyRead();
    void onSocketDisconnected();
    void onScanTimer();

private:
    struct Link {
        QTcpSocket* socket;
        protocol::Iec104SlaveSession* session;
        // 本主站连接已通过 SBO 选择的遥控/遥设表（键为 (targetKind, id)，值为选择有效截止毫秒时标）。
        QHash<ControlKey, qint64> selectedControls;
    };
    // 一次扫描里要上送的变化。
    typedef QVector<protocol::Iec104SlavePoint> PointList;
    // 上一次上送给主站的码值、原始工程值和品质，用于判断变化与死区抑制（CFGDIAODUSIG.YCRANGE）。
    // known 为 false 表示还没读到过。
    struct PointState {
        bool known;
        bool substituted;
        double value;
        double engValue;
        quint8 quality;
    };

    // 等结论的遥控。选择等结论后回 ACTCON；执行写入即回 ACTCON，结论到达后回 ACTTERM；超时按否定回复。
    // 结论是 scada 写在结果队列里的（设备回执经 scada 确认后给），按写命令时取的请求编号对上。
    struct PendingControl {
        QTcpSocket* socket;
        protocol::Iec104SlaveCommand command;
        qint64 ctrlSignalId;
        int targetKind;
        int controlStep;
        qint64 requestId;
        qint64 deadlineMs;
    };

    int indexOfSocket(QObject* socket) const;
    QVector<QPointer<QTcpSocket> > snapshotSockets() const;
    bool hasStartedLink() const;
    void updateLinkState();
    void seedInitialStates();
    void buildIndexes();
    void refreshSnapshot(bool includeMonitor, bool includePower);
    bool decodePointFromSnapshot(int pointIndex, protocol::Iec104SlavePoint* point,
                                 double* engValue = nullptr, qint64* rawStatus = nullptr) const;
    void formatDigitalPoint(const PointBinding& binding, const rtdb::DigitalValue& digital,
                            protocol::Iec104SlavePoint* point, double* engValue) const;
    void formatAnalogPoint(const PointBinding& binding, const rtdb::AnalogValue& analog,
                           protocol::Iec104SlavePoint* point, double* engValue) const;
    void formatPowerPoint(const PointBinding& binding, const rtdb::PowerValue& power,
                          protocol::Iec104SlavePoint* point, double* engValue) const;
    bool forwardSender() const;
    void addLink(QTcpSocket* socket);
    void scheduleReconnect();
    void pushRound(qint64 now);
    bool peerAllowed(const QHostAddress& peer) const;
    bool controlEnabledByYx(QString* reason) const;
    void warnDuplicateAddresses() const;
    bool readPoint(const PointBinding& binding, protocol::Iec104SlavePoint* point,
                   double* engValue = nullptr) const;
    void encodeAnalog(const PointBinding& binding, double value,
                      protocol::Iec104SlavePoint* point) const;
    static PointState stateOf(const protocol::Iec104SlavePoint& point, double engValue = 0.0,
                              qint64 rawStatus = 0);
    const ControlBinding* findControl(int pointId) const;
    bool writeFrames(QTcpSocket* socket, const QVector<QByteArray>& frames);
    void answerStationInterrogation(int index, quint8 originator = 0);
    void answerRead(int index, const protocol::Iec104SlaveCommand& command);
    void handleEvent(int index, const protocol::Iec104SlaveEvent& event, qint64 now);
    void handleCommand(int index, const protocol::Iec104SlaveCommand& command);
    // 五防校验之后：不允许下发回否定确认，允许就带上五防结果和操作人写进命令队列。
    // socket 为空表示主站已断开。
    void onWfChecked(QTcpSocket* socket, const protocol::Iec104SlaveCommand& command,
                     const rtdb::CommandValue& value, const wf::CheckResult& result);
    // scada 对调度遥控的拒绝、超时（结果队列里 scada 写的结论）：对应的等待项立即回否定。
    void applyScadaConclusions(qint64 now);
    static bool commandValueOf(const protocol::Iec104SlaveCommand& command,
                               const ControlBinding& binding,
                               int fullScaleCode,
                               rtdb::CommandValue* value);
    QVector<protocol::Iec104SlavePoint> counterPoints();
    void tickLinks(qint64 now);
    void forwardSoe(qint64 now);
    void resendSoePoints(qint64 now);
    void sendChangesToStarted(const PointList& points, qint64 now);
    const PointBinding* findSoePoint(qint64 signalId) const;
    void expireControls(qint64 now);
    void finishControl(const PendingControl& pending, bool success, qint64 now);
    void recordDispatchAudit(const QString& event, QTcpSocket* socket,
                             const protocol::Iec104SlaveCommand* command,
                             const rtdb::CommandValue* value, int resultCode,
                             const QString& note) const;

    PortConfig m_config;
    rtdb::RtdbMng* m_db;
    QTcpServer m_server;
    QTimer m_scanTimer;
    QVector<Link> m_links;
    QVector<PointState> m_states;
    // O(1) 查找索引与批量断面快照缓冲：避免 100ms 扫描和大点数总召逐点读 RTDB 与线性查找。
    QHash<qint64, int> m_soeIndex;
    QHash<int, int> m_controlIndex;
    QHash<int, int> m_pointIdIndex;
    QVector<int> m_batchSlots;
    std::vector<std::int64_t> m_ycIds;
    std::vector<std::int64_t> m_yxIds;
    std::vector<std::int64_t> m_ymIds;
    std::vector<rtdb::AnalogValue> m_ycSnap;
    std::vector<bool> m_ycFound;
    std::vector<rtdb::DigitalValue> m_yxSnap;
    std::vector<bool> m_yxFound;
    std::vector<rtdb::PowerValue> m_ymSnap;
    std::vector<bool> m_ymFound;
    // 子站会话用的端口：与配置相同，但 PARANETPORT 是实际监听的端口（配置为 0 时由系统选）。
    protocol::CommPortLink m_sessionPort;
    // SOE 的只读游标：start 时定在末尾，之后只读新记录，不消费 scada 的 SOE 队列。
    rtdb::QueueCursor m_soeCursor;
    QVector<PendingControl> m_pending;
    wf::Checker* m_wfChecker;
    const wf::StateView* m_wfView;
    QString m_operatorName;
    QString m_sourceName;
    // 结果队列的只读游标：start 时定在末尾，只看 scada 写的结论，不出队。
    rtdb::QueueCursor m_resultCursor;
    // 正向隔离发送方：正在连的套接字（连上后转入 m_links）、重连定时、下一轮全数据的时间。
    QTcpSocket* m_connecting;
    QTimer m_reconnectTimer;
    qint64 m_nextPushMs;
    int m_lastLinkState;
    ControlAuditLog* m_auditLog;
};

}  // namespace front
}  // namespace arp

#endif
