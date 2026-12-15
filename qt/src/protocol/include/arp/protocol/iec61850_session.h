#ifndef ARP_PROTOCOL_IEC61850_SESSION_H
#define ARP_PROTOCOL_IEC61850_SESSION_H

#include "arp/protocol/export.h"

#include "arp/protocol/mms_pdu.h"
#include "arp/protocol/osi_tpkt.h"
#include "arp/protocol/session.h"

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QString>
#include <QtCore/QVector>

#include <deque>

namespace arp {
namespace protocol {

// 单条报告控制块配置（来自 RCBTABLE61850，LDNAME 已完成 SERVERNAME61850 -> IEDNAME 替换）。
struct Iec61850RcbConfig {
    QString ldName;
    QString rcbName;
    QString dataSetName;
    bool buffered;
    int intgPdMs;

    Iec61850RcbConfig()
        : buffered(true)
        , intgPdMs(180000)
    {
    }
};

// IEC 61850 MMS 客户端会话配置。
struct Iec61850SessionConfig {
    QString iedName;
    int aRcbNo;
    int bRcbNo;
    int keepaliveIntervalMs;
    int requestTimeoutMs;
    int keepaliveFailLimit;
    int rcbSilentTimeoutMs;
    int rcbGiMaxRetries;
    bool queryAttrBeforeControl;
    // 严格增强安全控制（ctlModel=3/4）：$Oper 收到 WriteResponse(ok) 后需等待 CommandTermination+ 才报成功。
    bool awaitCommandTermination;
    OsiAddressParams osi;
    QVector<Iec61850RcbConfig> rcbs;

    Iec61850SessionConfig()
        : aRcbNo(1)
        , bRcbNo(2)
        , keepaliveIntervalMs(20000)
        , requestTimeoutMs(5000)
        , keepaliveFailLimit(3)
        , rcbSilentTimeoutMs(120000)
        , rcbGiMaxRetries(4)
        , queryAttrBeforeControl(false)
        , awaitCommandTermination(false)
    {
    }
};

// 收到的 MMS 报告事件。
struct Iec61850ReportEvent {
    int netSide;
    QString rcbKey;
    MmsReport report;

    Iec61850ReportEvent()
        : netSide(NetSideA)
    {
    }
};

// 控制结果回报。controlStep 取值与 arp::scada::control_phase 一致（1=选择, 2=执行, 3=撤销, 0=直控）。
struct Iec61850ControlEvent {
    qint64 ctrlSignalId;
    int controlStep;
    bool success;
    int addCause;
    QString detail;

    Iec61850ControlEvent()
        : ctrlSignalId(0)
        , controlStep(0)
        , success(false)
        , addCause(0)
    {
    }
};

// BRCB 断点续传 EntryID 更新通知（供上层通过 QSaveFile 原子落盘）。
struct Iec61850EntryIdUpdate {
    QString rcbKey;
    QByteArray entryId;
};

// IEC 61850 定值区控制块（SGCB）切换与返校回报。
struct Iec61850SgEvent {
    qint64 ctrlSignalId;
    QString ldName;
    QString sgcbName;
    bool success;
    quint32 activeSg;
    int addCause;
    QString detail;

    Iec61850SgEvent()
        : ctrlSignalId(0)
        , success(false)
        , activeSg(0)
        , addCause(0)
    {
    }
};

// IEC 61850 MMS 客户端规约会话（A/B 双网独立建链、8 步 RCB 使能、EntryID 断点续传、
// VMD GetNameList 心跳保活、RCB 静默补召、SBOw/Direct 遥控）。纯状态机，不碰套接字。
class ARP_PROTOCOL_EXPORT Iec61850ClientSession : public Session {
public:
    explicit Iec61850ClientSession(const ProtocolName& name);
    ~Iec61850ClientSession() override;

    void setConfig(const Iec61850SessionConfig& config);
    const Iec61850SessionConfig& config() const;

    // 启动前载入已落盘的 BRCB EntryID（键为 "<LDNAME>/<RCBNAME>"）。
    void setInitialEntryIds(const QHash<QString, QByteArray>& entryIds);
    QHash<QString, QByteArray> entryIds() const;

    // 启动某侧关联（发出 COTP CR）。单网由 onOpened 调 NetSideA；双网由 notePathUp 自动触发。
    void startAssociation(int netSide, qint64 nowMs);
    // 喂入从传输收到的原始字节流。
    SessionError feed(const QByteArray& bytes, qint64 nowMs, int netSide = NetSideA);

    // 发起遥控请求（controlStep: 1=选择, 2=执行, 3=撤销, 0=直接执行；ctlValMode: 0=bool, 1=int,
    // 2=float32；mmsVarName 指向 $SP$SGCB/$ActSG 时自动走定值区切换与返校流程）。
    // 返回 false 表示当前无可用关联或在途冲突。
    bool requestControl(qint64 ctrlSignalId, const QString& mmsVarName, int controlStep,
                        bool ctlBoolVal, int ctlValMode, double numericVal, quint8 checkBits,
                        qint64 nowMs);

    // 发起 IEC 61850 定值区切换（写 <ldName>/<sgcbName>$ActSG = Unsigned(targetGroup) 并读回返校）。
    bool requestSelectActiveSg(qint64 ctrlSignalId, const QString& ldName, const QString& sgcbName,
                               quint32 targetGroup, qint64 nowMs);

    void takeOutgoing(QVector<QByteArray>* frames, QVector<int>* sides);
    bool takeReport(Iec61850ReportEvent* out);
    bool takeControlEvent(Iec61850ControlEvent* out);
    bool takeEntryIdUpdate(Iec61850EntryIdUpdate* out);
    bool takeSgEvent(Iec61850SgEvent* out);

    SessionTick onTick(qint64 nowMs) override;
    SessionTick notePathDown(int netSide, qint64 nowMs) override;
    SessionTick notePathUp(int netSide, qint64 nowMs) override;
    bool hasOutstanding() const override;
    void cancelOutstanding() override;
    void takeImmediateActions(QVector<YxFieldWrite>* writes, QVector<int>* closeSides) override;

    bool sideReady(int netSide) const;

private:
    enum AssocPhase {
        AssocDown = 0,
        AssocWaitCotpCc = 1,
        AssocWaitAssociate = 2,
        AssocEnablingRcb = 3,
        AssocReady = 4
    };

    enum PendingReqKind {
        ReqNone = 0,
        ReqRcbStep = 1,
        ReqKeepalive = 2,
        ReqSilentGi = 3,
        ReqControlAttr = 4,
        ReqControlWrite = 5,
        ReqSgcbReadNum = 6,
        ReqSgcbWriteAct = 7,
        ReqSgcbVerifyAct = 8,
        ReqSboRead = 9,
        ReqRcbReadRptId = 10
    };

    struct RcbRuntime {
        QString ldName;
        QString rcbName;      // 改写尾号后的本侧 RCB 名
        QString rcbKey;       // ldName + "/" + rcbName
        QString dataSetName;  // 模板/替换后数据集引用（报文中省略 DataSet 字段时回填）
        QString rptId;
        bool buffered;
        int intgPdMs;
        bool enabled;
        qint64 lastReportMs;
        int giRetries;
        bool pendingOvflGi;   // 收到 BRCB BufOvfl=true 标记，待补发 $GI=1 全量对账
        qint64 lastOvflGiMs;

        RcbRuntime()
            : buffered(true)
            , intgPdMs(180000)
            , enabled(false)
            , lastReportMs(0)
            , giRetries(0)
            , pendingOvflGi(false)
            , lastOvflGiMs(0)
        {
        }
    };

    struct PendingReq {
        PendingReqKind kind;
        quint32 invokeId;
        qint64 sentAtMs;
        int rcbIndex;
        int rcbStep;
        qint64 ctrlSignalId;
        int controlStep;
        QString controlFullRef;
        bool ctlBoolVal;
        int ctlValMode;
        double numericVal;
        quint8 checkBits;
        quint8 ctlNum;
        quint32 targetSg;
        QString sgcbDomain;
        QString sgcbBaseItem;
        bool emitControlEvent;

        PendingReq()
            : kind(ReqNone)
            , invokeId(0)
            , sentAtMs(0)
            , rcbIndex(-1)
            , rcbStep(0)
            , ctrlSignalId(0)
            , controlStep(0)
            , ctlBoolVal(false)
            , ctlValMode(0)
            , numericVal(0.0)
            , checkBits(0)
            , ctlNum(0)
            , targetSg(0)
            , emitControlEvent(true)
        {
        }
    };

    struct SideState {
        int netSide;
        AssocPhase phase;
        OsiTpktFramer framer;
        QByteArray cotpReassembly;
        int maxTpduSize;
        int maxOutstandingReqs;
        quint32 nextInvokeId;
        qint64 phaseStartedMs;
        qint64 lastKeepaliveMs;
        int missedKeepalives;
        int currentRcbIndex;
        int currentRcbStep;
        int singleRcbTarget;  // >= 0 表示 AssocReady 下局部单块使能该 RCB，不连坐后续 RCB
        // 按 invokeId 索引的在途 MMS 请求表（受协商并发窗口约束），避免遥控覆盖在途保活或静默 GI。
        QHash<quint32, PendingReq> pendingReqs;
        QVector<RcbRuntime> rcbs;
        QHash<QString, int> rptIdToRcb;

        SideState()
            : netSide(NetSideA)
            , phase(AssocDown)
            , maxTpduSize(1024)
            , maxOutstandingReqs(10)
            , nextInvokeId(1)
            , phaseStartedMs(0)
            , lastKeepaliveMs(0)
            , missedKeepalives(0)
            , currentRcbIndex(0)
            , currentRcbStep(0)
            , singleRcbTarget(-1)
        {
        }
    };

    struct ControlSelection {
        bool active;
        qint64 ctrlSignalId;
        QString baseVarRef;
        int netSide;
        quint8 ctlNum;
        qint64 selectedAtMs;

        ControlSelection()
            : active(false)
            , ctrlSignalId(0)
            , netSide(NetSideA)
            , ctlNum(1)
            , selectedAtMs(0)
        {
        }
    };

    // 增强安全控制下，WriteResponse(ok) 之后仍可能收到延迟到达的 LastApplError 或 CommandTermination，
    // 留短窗口并核对对象前缀后承接。
    struct RecentControl {
        bool active;
        bool awaitingTermination;
        qint64 ctrlSignalId;
        int controlStep;
        int netSide;
        quint8 ctlNum;
        qint64 writtenAtMs;
        QString controlFullRef;

        RecentControl()
            : active(false)
            , awaitingTermination(false)
            , ctrlSignalId(0)
            , controlStep(0)
            , netSide(NetSideA)
            , ctlNum(0)
            , writtenAtMs(0)
        {
        }
    };

    int sideIndexOf(int netSide) const;
    void resetSide(SideState* side);
    void buildSideRcbs(SideState* side);
    void queueFrame(int netSide, const QByteArray& tpktFrame);
    void sendOsiMms(SideState* side, const QByteArray& mmsPdu);
    void startNextRcbStep(SideState* side, qint64 nowMs);
    void advanceRcbStep(SideState* side, qint64 nowMs);
    void handleSpdu(SideState* side, const QByteArray& spdu, qint64 nowMs);
    void handleMmsPdu(SideState* side, const QByteArray& mmsPdu, qint64 nowMs);
    void handleConfirmedResp(SideState* side, const MmsConfirmedRespInfo& resp, qint64 nowMs);
    void handleConfirmedError(SideState* side, const MmsConfirmedErrorInfo& err, qint64 nowMs);
    void handleApplError(SideState* side, const MmsLastApplError& applErr, qint64 nowMs);
    void emitControlFailure(const PendingReq& req, int addCause, const QString& detail);
    void emitSgEvent(const PendingReq& req, bool success, quint32 activeSg, int addCause,
                     const QString& detail);
    void failControlOrSgcbReq(const PendingReq& req, int addCause, const QString& detail);
    void failSideControlRequests(SideState* side, int addCause, const QString& detail);
    bool requestSgcbControl(qint64 ctrlSignalId, const QString& mmsVarName, int controlStep,
                            double numericVal, qint64 nowMs);
    void failSide(SideState* side, qint64 nowMs);
    void updateOverallLinkState();
    int pickControlSide() const;
    quint32 allocInvokeId(SideState* side);
    bool hasPendingKind(const SideState& side, PendingReqKind kind) const;
    bool hasPendingControl(const SideState& side) const;
    bool hasAnyPendingControl() const;
    void readBackRcbRptId(SideState* side, int rcbIndex, qint64 nowMs);
    void handleRcbEnableFailure(SideState* side, int rcbIndex, qint64 nowMs);
    bool hasPendingSilentGi(const SideState& side, int rcbIndex) const;
    bool findPendingControlWrite(const SideState& side, quint32* invokeIdOut) const;
    void tryTriggerOverflowGi(SideState* side, int rcbIndex, qint64 nowMs);
    void sendControlWrite(SideState* side, qint64 ctrlSignalId, int controlStep,
                          const QString& targetVarRef, bool ctlBoolVal, int ctlValMode,
                          double numericVal, quint8 ctlNum, quint8 checkBits, bool isCancel,
                          qint64 nowMs);

    Iec61850SessionConfig m_config;
    SideState m_sides[2];
    QHash<QString, QByteArray> m_entryIds;
    ControlSelection m_selection;
    RecentControl m_recentControl;
    quint8 m_ctlNumSeq;
    QVector<QByteArray> m_outFrames;
    QVector<int> m_outSides;
    std::deque<Iec61850ReportEvent> m_reports;
    std::deque<Iec61850ControlEvent> m_controlEvents;
    std::deque<Iec61850EntryIdUpdate> m_entryIdUpdates;
    std::deque<Iec61850SgEvent> m_sgEvents;
    QVector<YxFieldWrite> m_immediateYxWrites;
    QVector<int> m_immediateCloseSides;
};

}  // namespace protocol
}  // namespace arp

#endif
