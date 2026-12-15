#ifndef ARP_STANDBY_IMAGE_SYNC_H
#define ARP_STANDBY_IMAGE_SYNC_H

// 双机实时断面同步：变化量增量 + 分片周期全量校核。
//
// 主机：每个扫描周期按 ID 成批读本机实时库的遥测、遥信、遥脉断面，与上次发出的影子比较，
// 变了的点编进增量帧；每个校核周期另发一片（一个断面表里连续的若干点）已发出的值，轮转覆盖全部点。
// 增量帧与校核帧共用一个帧序号，按序号顺序生成。帧留在重发缓冲里，直到备机确认。
// 备机：按帧序号顺序应用（乱序的先缓存），定期回确认（已应用到的序号）；发现缺号时请求重发，
// 主机缓冲里已经没有的，主机回「跳到」并把影子作废，下一次扫描整表重发（全量补齐）。
// 主机换了（进程重启或主备切换）以纪元区分：备机看到新纪元就请求一次全量。
// 校核帧应用前与备机现有断面比较，不一致的点数记为「校正」，正常运行时应为 0。
//
// 报文都经 netbus 的 TCP 总线发，A、B 两个平面各发一份，由 netbus 按发送序号去重；
// 本层再按帧序号去重，同一帧不会应用两次。

#include "arp/netbus/net_bus.h"
#include "arp/rtdb/capacity_warning.h"

#include <QByteArray>
#include <QMap>
#include <QString>
#include <QtGlobal>

#include <cstdint>
#include <vector>

namespace arp {
namespace standby {

// 断面表。下标也是报文里的表号。
enum ImageTable {
    ImageAnalog = 0,
    ImageDigital = 1,
    ImagePower = 2
};
const int kImageTableCount = 3;

// 断面的一条记录。遥测、遥信、遥脉统一成这个形状：extra 是遥测的 BREAKLIMIT、遥信的
// 未确认标志 unacked，遥脉不用（0）。value、status、time 对应 REALVALUE、STATUS、CURRENTTIMETAG；
// 遥测另带无死区原始采集值 rawFieldValue 与新鲜度标记（供备机升主后闭环控制无缝读取 readYcRawBatch）。
struct ImageRecord {
    qint64 id;
    double value;
    qint64 status;
    qint64 time;
    qint64 extra;
    double rawFieldValue;
    qint64 rawFieldMonoMs;
    bool hasRawField;
    bool rawFieldFresh;

    ImageRecord()
        : id(0)
        , value(0.0)
        , status(0)
        , time(0)
        , extra(0)
        , rawFieldValue(0.0)
        , rawFieldMonoMs(0)
        , hasRawField(false)
        , rawFieldFresh(false)
    {
    }
};

// 同步计数，写进节点的只读状态文件，自检据此算带宽、核对去重和补帧。
struct ImageSyncStats {
    quint64 epoch = 0;
    quint64 framesSent = 0;
    quint64 bytesSent = 0;
    quint64 deltaRecords = 0;
    quint64 checkFrames = 0;
    quint64 resentFrames = 0;
    quint64 fullPasses = 0;
    quint64 ackedSeq = 0;
    quint64 framesApplied = 0;
    quint64 recordsApplied = 0;
    quint64 duplicateFrames = 0;
    quint64 gapRequests = 0;
    quint64 jumps = 0;
    quint64 corrections = 0;
    quint64 appliedSeq = 0;
    // 备机看到的主机纪元个数（主机重启或切换一次加一）。
    quint64 epochsSeen = 0;
    // 主机扫描：次数、总耗时与最长一次（微秒）。
    quint64 scans = 0;
    quint64 scanTotalUs = 0;
    quint64 scanMaxUs = 0;
};

class ImageSync {
public:
    // 报文正文的第一个字节，用来与心跳等其他报文区分。
    static const char kTagData = 'D';
    static const char kTagAck = 'A';
    static const char kTagRequest = 'R';
    static const char kTagJump = 'J';
    static const char kTagKeepalive = 'K';

    ImageSync();

    // 要同步的点。三个表各一张 ID 表，升序。
    void setIds(ImageTable table, const std::vector<qint64> &ids);

    // 当主机：开一个新纪元，影子作废，下一次扫描把全部点当作变化发出。
    void becomeMaster(quint64 epoch);
    // 当备机：等主机的帧，看到纪元就请求全量。
    void becomeStandby();

    // 主机每轮调用：到扫描周期就扫描并发增量，到校核周期就发一片校核。
    void masterTick(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    // 备机每轮调用：定期发确认，有缺号时请求重发。
    void standbyTick(qint64 nowMs, netbus::NetBus *bus, const QString &process);

    // 收到一条同步报文（正文第一个字节是上面的标签之一）。返回是否是同步报文。
    // 主机只处理确认与请求，备机只处理数据帧与跳到。
    bool handleMessage(const QByteArray &payload, bool master, qint64 nowMs, netbus::NetBus *bus,
                       const QString &process);

    static bool isSyncMessage(const QByteArray &payload);

    // 自检用：备机丢掉接下来收到的 count 个数据帧，模拟丢帧，验证缺号请求与重发。
    void dropNextFrames(int count);

    const ImageSyncStats &stats() const;

private:
    struct TableState {
        std::vector<qint64> ids;
        std::vector<ImageRecord> shadow;
        std::vector<qint64> shadowRawMonoMs;
        std::vector<char> known;
    };

    // 主机
    bool isSendWindowFull() const;
    void scan(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void sendCheckShard(netbus::NetBus *bus, const QString &process);
    void sendKeepalive(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    bool sendFrame(char kind, const QByteArray &sections, netbus::NetBus *bus,
                   const QString &process);
    void onAck(quint64 epoch, quint64 seq, qint64 nowMs);
    void onRequest(quint64 epoch, quint64 fromSeq, quint64 toSeq, qint64 nowMs,
                   netbus::NetBus *bus, const QString &process);
    bool sendRaw(const QByteArray &payload, netbus::NetBus *bus, const QString &process);
    void requestFullPass(netbus::NetBus *bus, const QString &process);

    // 备机
    void onData(const QByteArray &payload, netbus::NetBus *bus, const QString &process);
    void onJump(quint64 epoch, quint64 toSeq);
    void onKeepalive(quint64 epoch, quint64 masterAlive);
    void applyFrame(const QByteArray &payload);
    // 成批回写少写了 rejected 条：断面表已满时报实时库容量不够（备机的实时库比主机小）。
    void noteShortfall(int table, int rejected);
    void drainPending();
    void sendAck(netbus::NetBus *bus, const QString &process);
    void sendRequest(quint64 fromSeq, quint64 toSeq, netbus::NetBus *bus, const QString &process);

    TableState m_tables[kImageTableCount];
    ImageSyncStats m_stats;
    bool m_master;
    // 主机
    quint64 m_epoch;
    quint64 m_nextSeq;
    QMap<quint64, QByteArray> m_history;
    qint64 m_lastScanMs;
    qint64 m_lastCheckMs;
    qint64 m_lastKeepaliveMs;
    qint64 m_lastObservedDataBeat;
    qint64 m_lastObservedDataBeatMonoMs;
    int m_checkTable;
    std::size_t m_checkOffset;
    // 大规模断面同步发送窗口与分步扫描游标：避免单轮扫描一次倾倒数 MB 拥塞双网。
    int m_scanTable;
    std::size_t m_scanOffset;
    bool m_scanActive;
    quint64 m_windowBaseSeq;
    // 同一个缺号短时间内只重发一次：A、B 两平面各送来一份请求，备机也会重复请求。
    quint64 m_lastResendFrom;
    qint64 m_lastResendMs;
    // 备机
    quint64 m_peerEpoch;
    quint64 m_expectedSeq;
    bool m_haveExpected;
    QMap<quint64, QByteArray> m_pending;
    qint64 m_lastAckMs;
    qint64 m_gapSinceMs;
    qint64 m_lastRequestMs;
    bool m_wantFull;
    int m_dropFrames;
    rtdb::CapacityWarning m_capacityWarning;
};

}  // namespace standby
}  // namespace arp

#endif
