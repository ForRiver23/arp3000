#ifndef ARP_FRONT_IEC104_FORWARD_CHANNEL_H
#define ARP_FRONT_IEC104_FORWARD_CHANNEL_H

#include "arp/front/port_config.h"
#include "arp/protocol/iec104_slave_session.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtCore/QVector>
#include <QtNetwork/QTcpServer>

class QTcpSocket;

namespace arp {
namespace protocol {
class Iec104SlaveSession;
}  // namespace protocol

namespace front {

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
// 选择、执行、撤销各写一条进实时库命令队列，由 scada 与前置的既有流程处理：
// 选择和撤销等设备结果后确认（撤销回 COT 9），执行写入即确认、结果到达后激活终止。
// 设点三种和步调节按 scada 的 control_type 约定写进命令队列（越界否定）；位串命令否定；
// 点号不认识回 COT 47。电能召唤读转发表里的累计量点（RTPOWER）应答。
// 对时否定确认（本端不改系统时钟）。SOE 转发点的变位经 SOE 队列带时标上送。
// 正向隔离（ISOLATION=FORWARD）时本端是只发的发送方：不监听，作为客户端连 PARANETADDR:PARANETPORT
// （隔离装置内侧映射地址），断开后按间隔重连；连上立即送一轮总召数据（激活确认、COT 20、激活终止），
// 之后每 GIPERIOD 一轮，变化和 SOE 照常上送；不等 STARTDT 和确认，收到的字节丢弃。
class Iec104ForwardChannel : public QObject {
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
    const PortConfig& config() const;

public slots:
    // 设备的遥控结果，签名与 PortChannel::controlFinished 相同。只处理本通道等待结果的遥控。
    void onControlFinished(qint64 ctrlSignalId, int controlStep, int result);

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
    };
    // 一次扫描里要上送的变化。
    typedef QVector<protocol::Iec104SlavePoint> PointList;
    // 上一次上送给主站的码值和品质，用于判断变化。known 为 false 表示还没读到过。
    struct PointState {
        bool known;
        double value;
        quint8 quality;
    };

    // 等设备结果的遥控。选择等结果后回 ACTCON；执行写入即回 ACTCON，结果到达后回 ACTTERM；超时按否定回复。
    struct PendingControl {
        QTcpSocket* socket;
        protocol::Iec104SlaveCommand command;
        qint64 ctrlSignalId;
        int controlStep;
        qint64 deadlineMs;
    };

    int indexOfSocket(QObject* socket) const;
    bool forwardSender() const;
    void addLink(QTcpSocket* socket);
    void scheduleReconnect();
    void pushRound(qint64 now);
    void warnDuplicateAddresses() const;
    bool readPoint(const PointBinding& binding, protocol::Iec104SlavePoint* point) const;
    void encodeAnalog(const PointBinding& binding, double value,
                      protocol::Iec104SlavePoint* point) const;
    static PointState stateOf(const protocol::Iec104SlavePoint& point);
    const ControlBinding* findControl(int pointId) const;
    void writeFrames(QTcpSocket* socket, const QVector<QByteArray>& frames);
    void answerStationInterrogation(int index);
    void answerRead(int index, const protocol::Iec104SlaveCommand& command);
    void handleEvent(int index, const protocol::Iec104SlaveEvent& event, qint64 now);
    void handleCommand(int index, const protocol::Iec104SlaveCommand& command);
    static bool commandValueOf(const protocol::Iec104SlaveCommand& command,
                               rtdb::CommandValue* value);
    QVector<protocol::Iec104SlavePoint> counterPoints() const;
    void tickLinks(qint64 now);
    void forwardSoe(qint64 now);
    void resendSoePoints(qint64 now);
    void sendChangesToStarted(const PointList& points, qint64 now);
    const PointBinding* findSoePoint(qint64 signalId) const;
    void expireControls(qint64 now);
    void finishControl(const PendingControl& pending, bool success, qint64 now);

    PortConfig m_config;
    rtdb::RtdbMng* m_db;
    QTcpServer m_server;
    QTimer m_scanTimer;
    QVector<Link> m_links;
    QVector<PointState> m_states;
    // 子站会话用的端口：与配置相同，但 PARANETPORT 是实际监听的端口（配置为 0 时由系统选）。
    protocol::CommPortLink m_sessionPort;
    // SOE 的只读游标：start 时定在末尾，之后只读新记录，不消费 scada 的 SOE 队列。
    rtdb::QueueCursor m_soeCursor;
    QVector<PendingControl> m_pending;
    // 正向隔离发送方：正在连的套接字（连上后转入 m_links）、重连定时、下一轮全数据的时间。
    QTcpSocket* m_connecting;
    QTimer m_reconnectTimer;
    qint64 m_nextPushMs;
};

}  // namespace front
}  // namespace arp

#endif
