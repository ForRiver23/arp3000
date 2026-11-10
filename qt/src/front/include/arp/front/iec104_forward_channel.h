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

// 调度转发：IEC 60870-5-104 子站（服务端）。监听 PARANETPORT，每个主站连接一个生产子站会话。
// 点的号是转发表的序号 DDSEQID（PointBinding.pointId），信号号是断面的遥测、遥信号。
// 总召唤回断面全部点；断面值变化后对已启动的连接以 COT 3 上送。
// 主站的遥控按 DDSEQID 找到遥控信号（ControlBinding），选择、执行各写一条进实时库命令队列，
// 由 scada 与前置的既有选择、执行流程处理；写入成功则对主站确认，否则否定确认。
// 本通道不取 scada 正在消费的队列（遥测遥信只读断面）；SOE 转发（YXSOETRANSFER）第一版不做。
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

public slots:
    // 设备的遥控结果，签名与 PortChannel::controlFinished 相同。只处理本通道等待结果的遥控。
    void onControlFinished(qint64 ctrlSignalId, int controlStep, int result);

private slots:
    void onNewConnection();
    void onSocketReadyRead();
    void onSocketDisconnected();
    void onScanTimer();

private:
    struct Link {
        QTcpSocket* socket;
        protocol::Iec104SlaveSession* session;
    };
    // 上一次上送给主站的值，用于判断变化。known 为 false 表示还没读到过。
    struct PointState {
        bool known;
        double value;
        bool invalid;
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
    bool readPoint(const PointBinding& binding, protocol::Iec104SlavePoint* point, double* value,
                   bool* invalid) const;
    const ControlBinding* findControl(int pointId) const;
    void writeFrames(QTcpSocket* socket, const QVector<QByteArray>& frames);
    void answerGeneralInterrogation(int index, quint8 qoi);
    void handleCommand(int index, const protocol::Iec104SlaveCommand& command);
    void forwardSoe(qint64 now);
    void resendSoePoints(qint64 now);
    void sendChangeToStarted(const protocol::Iec104SlavePoint& point, qint64 now);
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
};

}  // namespace front
}  // namespace arp

#endif
