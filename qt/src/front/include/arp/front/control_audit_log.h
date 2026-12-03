#ifndef ARP_FRONT_CONTROL_AUDIT_LOG_H
#define ARP_FRONT_CONTROL_AUDIT_LOG_H

#include "arp/front/export.h"

#include <QtCore/QByteArray>
#include <QtCore/QMutex>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

class QHostAddress;

namespace arp {
namespace front {

// 单条控制/遥调原始报文取证记录（写入按日滚动的 JSONL 文件，独立于在线报文监视订阅）。
struct ControlAuditRecord {
    qint64 utcMs;
    qint64 monoMs;
    QString event;         // dispatch_rx / dispatch_reject_peer / device_tx / device_rx
    QString lane;          // dispatch / M / A
    qint64 portId;
    qint64 channelId;      // 调度通道 hostId，采集通道为 0
    qint64 requestId;
    quint64 autoReqSeq;
    int targetKind;
    qint64 signalId;
    int controlType;
    int operType;
    int controlStep;
    double value;
    int originator;        // IEC 104 OA，无则为 -1
    int resultCode;        // scada::control_result，无则为 -1
    QString peerEndpoint;  // 规范化 IP:Port（或串口/CAN 设备名）
    QString sourceName;
    QByteArray rawFrame;
    QString note;

    ControlAuditRecord()
        : utcMs(0)
        , monoMs(0)
        , event()
        , lane()
        , portId(0)
        , channelId(0)
        , requestId(0)
        , autoReqSeq(0)
        , targetKind(0)
        , signalId(0)
        , controlType(-1)
        , operType(-1)
        , controlStep(-1)
        , value(0.0)
        , originator(-1)
        , resultCode(-1)
        , peerEndpoint()
        , sourceName()
        , rawFrame()
        , note()
    {
    }
};

// 规范化对端地址：IPv4 映射的 IPv6（::ffff:a.b.c.d）还原为纯 IPv4，拼成 ip:port。
ARP_FRONT_IO_EXPORT QString formatPeerEndpoint(const QHostAddress& address, quint16 port);
// 大写空格分隔十六进制报文字符串（如 "68 0E 00 00"）。
ARP_FRONT_IO_EXPORT QString formatAuditHex(const QByteArray& bytes);
// 从大写/小写十六进制文本解析原始字节。
ARP_FRONT_IO_EXPORT QByteArray parseAuditHex(const QString& hexText);

// 控制类原始报文不可变落盘审计器：
//   - 按日分文件：<dir>/control_audit_YYYYMMDD.jsonl（UTF-8 无 BOM，LF 换行）；
//   - 单文件超 10 MB 自动顺延编号轮换（control_audit_YYYYMMDD.1.jsonl ...）；
//   - 目录为空时停用，不写磁盘（供默认无目录单测静默运行）。
class ARP_FRONT_IO_EXPORT ControlAuditLog {
public:
    static const qint64 kDefaultMaxFileBytes = 10 * 1024 * 1024;

    explicit ControlAuditLog(const QString& directory = QString());

    void setDirectory(const QString& directory);
    QString directory() const;
    void setMaxFileBytes(qint64 maxBytes);
    bool isEnabled() const;

    bool record(const ControlAuditRecord& entry);
    QString lastFilePath() const;

    // 供前置轻量显示界面或工具读取最近 N 条审计记录（按时间正序返回）。
    static QVector<ControlAuditRecord> readRecent(const QString& directory, int maxCount = 200);

private:
    QString resolveFilePathLocked(qint64 utcMs) const;

    mutable QMutex m_mutex;
    QString m_directory;
    qint64 m_maxFileBytes;
    QString m_lastFilePath;
};

}  // namespace front
}  // namespace arp

#endif  // ARP_FRONT_CONTROL_AUDIT_LOG_H
