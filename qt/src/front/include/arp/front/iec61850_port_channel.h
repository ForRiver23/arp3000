#ifndef ARP_FRONT_IEC61850_PORT_CHANNEL_H
#define ARP_FRONT_IEC61850_PORT_CHANNEL_H

#include "arp/front/export.h"
#include "arp/front/port_channel.h"
#include "arp/protocol/ber_codec.h"
#include "arp/protocol/iec61850_session.h"

#include <QtCore/QHash>
#include <QtCore/QTimer>
#include <QtCore/QVector>

#include <deque>

namespace arp {
namespace front {

class Iec61850FrontDriver;

// IEC 61850 MMS 装置采集通道：
// - 独立维护 A/B 双网 MMS 关联与 8 步 RCB 使能（A 网 ARCBNO、B 网 BRCBNO）；
// - 按 VARASSOCTABLE61850.MMSLEVEL 与 SOEASSOCTABLE61850.(STVALLEVEL/QLEVEL/TLEVEL) 解码报告；
// - 仅 ReasonCode=dchg(0x40) 写 SOE（防止总召/周期完整性报告引发 SOE 风暴），并跨 A/B 网去重；
// - 通过 QSaveFile 原子持久化每装置 BRCB EntryID 并在重连时断点续传；
// - 支持 Direct($Oper) / SBOw($SBOw->$Oper/$Cancel) 控制与 LastApplError 否定确认；
// - 双网全断时由基类 PortChannel 将全部点置 IV 无效。
class ARP_FRONT_IO_EXPORT Iec61850PortChannel : public PortChannel {
    Q_OBJECT
public:
    Iec61850PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~Iec61850PortChannel();

protected:
    bool buildSession() override;
    void destroySession() override;
    void onStopping() override;
    bool supportsCommand(const ControlBinding& binding,
                         const rtdb::CommandValue& command) const override;
    bool isControlBusy() const override;
    bool startScheduledCommand(const ScheduledCommand& item) override;

private slots:
    void onReport(const arp::protocol::Iec61850ReportEvent& event);
    void onControlEvent(const arp::protocol::Iec61850ControlEvent& event);
    void onEntryIdUpdated(const QString& rcbKey, const QByteArray& entryId);
    void onEntryIdSaveTimer();
    void onControlTimer();

private:
    struct ParsedVar {
        qint64 scadaLinkId;
        int appDataType;
        int mmsDataType;
        QString dataSetName;
        QString shortDataSet;
        protocol::Iec61850LevelPath path;
        PointBinding engineering;

        ParsedVar() : scadaLinkId(0), appDataType(0), mmsDataType(0), engineering() {}
    };

    struct ParsedSoe {
        qint64 scadaLinkId;
        QString dataSetName;
        QString shortDataSet;
        protocol::Iec61850LevelPath stValPath;
        protocol::Iec61850LevelPath qPath;
        protocol::Iec61850LevelPath tPath;

        ParsedSoe() : scadaLinkId(0) {}
    };

    struct SoeDedupeKey {
        qint64 yxSignalId;
        int value;
        qint64 timeMs;

        SoeDedupeKey() : yxSignalId(0), value(0), timeMs(0) {}
        SoeDedupeKey(qint64 id, int val, qint64 t) : yxSignalId(id), value(val), timeMs(t) {}
        bool operator==(const SoeDedupeKey& other) const
        {
            return yxSignalId == other.yxSignalId && value == other.value && timeMs == other.timeMs;
        }
    };

    struct SoeDedupeEntry {
        SoeDedupeKey key;
        qint64 recvMs;

        SoeDedupeEntry() : key(), recvMs(0) {}
    };

    friend inline uint qHash(const SoeDedupeKey& k, uint seed)
    {
        uint h = seed;
        h ^= ::qHash(k.yxSignalId, 0x9e3779b9u);
        h ^= (static_cast<uint>(k.value) * 2654435761u) + 0x9e3779b9u + (h << 6) + (h >> 2);
        h ^= ::qHash(k.timeMs, 0x85ebca6bu) + 0x9e3779b9u + (h << 6) + (h >> 2);
        return h;
    }

    struct PendingControl {
        bool active;
        qint64 ctrlSignalId;
        int targetKind;
        int controlStep;
        qint64 deadlineMs;

        PendingControl()
            : active(false), ctrlSignalId(0), targetKind(0), controlStep(0), deadlineMs(0)
        {
        }
    };

    void compileBindings();
    QString entryIdFilePath() const;
    QHash<QString, QByteArray> loadEntryIds() const;
    void saveEntryIds() const;
    void flushEntryIds();
    bool acceptReportTime(int appType, qint64 signalId, bool hasExplicitTime, qint64 timeMs,
                          bool isGiOrIntegrity = false);
    bool isDuplicateSoe(qint64 yxSignalId, int value, qint64 timeMs, qint64 nowMs);
    const Iec61850ControlBinding* findIec61850Control(int targetKind, qint64 ctrlSignalId) const;

    protocol::Iec61850ClientSession* m_iec61850;
    Iec61850FrontDriver* m_iecDriver;
    QVector<ParsedVar> m_vars;
    QVector<ParsedSoe> m_soes;
    // 按 (短数据集名 -> FCDA 索引 -> 绑定下标列表) 预建哈希索引，消除 onReport 线性全扫。
    QHash<QString, QHash<int, QVector<int> > > m_varsByDsFcda;
    QHash<QString, QHash<int, QVector<int> > > m_soesByDsFcda;
    // DA 级 FCDA 数据集下单独按 qPath.fcdaIndex0 建索引，以便纯品质变化（qchg）仅带 q FCDA 时也能刷新遥信品质。
    QHash<QString, QHash<int, QVector<int> > > m_soesByQDsFcda;
    QHash<ControlKey, int> m_iecControlIndex;
    QHash<QString, QByteArray> m_entryIds;
    bool m_entryIdsDirty;
    QTimer m_entryIdSaveTimer;
    QHash<qint64, qint64> m_lastPointTimeMs;
    QHash<qint64, int> m_lastDigital61850Quality;
    QHash<qint64, double> m_lastDigital61850Val;
    QHash<qint64, int> m_lastControlTargetKind;
    std::deque<SoeDedupeEntry> m_recentSoeOrder;
    QHash<SoeDedupeKey, qint64> m_recentSoeMap;
    PendingControl m_pending;
    QTimer m_controlTimer;
};

}  // namespace front
}  // namespace arp

#endif
