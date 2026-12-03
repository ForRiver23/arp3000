#ifndef ARP_SEQCTRL_SEQ_TYPES_H
#define ARP_SEQCTRL_SEQ_TYPES_H

#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QHash>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QVector>
#include <QtGlobal>

namespace arp {
namespace seqctrl {

// 顺控票项动作类型（对应 SEQCTRLTICKETITEM.ADDITIONALTYPE，本程序约定，待现场确认）。
enum StepActionType {
    StepControl = 0,        // 遥控项：经五防校验 + arp_scada 下发 SBO/直控 + 双确认
    StepCheck = 1,          // 条件/双确认检查项：仅评估执行/确认公式，不下发命令
    StepDelay = 2,          // 延时项：等待 DELAYTIME 秒
    StepSetpoint = 3,       // 遥设项：经 arp_scada 下发 ARPSET 设定值
    StepSettingGroup = 4,   // IEC 61850 保护定值区切换项（写 $SP$SGCB$ActSG + 读回返校 + HTRLYSETTINGLOG）
    StepManualConfirm = 5   // 人工确认/提示项：暂停等待运行人员确认
};

// 顺控异常处置策略（对应 SEQCTRLTICKET.DEALERRORTYPE / SEQCTRLTICKETITEM.DEALERRORTYPE，本程序约定）。
enum ErrorDealPolicy {
    ErrorAbort = 0,         // 中止整票（缺省最严格）
    ErrorSkipIfSafe = 1,    // 仅允许非安全检查/提示项跳过继续；五防/挂牌/遥控失败严禁跳过
    ErrorPauseForHuman = 2  // 暂停等待人工确认继续或中止
};

// 顺控票类型（SEQCTRLTICKET.TICKETTYPE，本程序约定）。
enum TicketKind {
    TicketStandard = 0,       // 标准顺控票
    TicketDispatchOneKey = 1, // 调度一键顺控票
    TicketSettingGroup = 2    // 定值区切换专票
};

// 顺控运行阶段。
enum class RunState {
    Idle = 0,
    Running = 1,
    Paused = 2,
    WaitProceed = 3,
    WaitManualConfirm = 4,
    Completed = 5,
    Aborted = 6,
    Failed = 7
};

// 单步执行状态。
enum class StepStatus {
    Pending = 0,
    CheckingPreCond = 1,
    CheckingWf = 2,
    Selecting = 3,
    Executing = 4,
    Confirming = 5,
    WaitingDelay = 6,
    WaitingManual = 7,
    Succeeded = 8,
    Skipped = 9,
    Failed = 10,
    Aborted = 11
};

// 顺控设备态组（对应 SEQDEVSTATUSGROUP 既有列）。
struct DevStatusGroup {
    qint64 DEVSTATUSGROUPID;
    QString DEVSTATUSGROUPNAME;
    qint64 LINKUNITID;
    qint64 SITEID;
    qint64 BAYID;
    qint64 LINKYSID;
    qint64 FILECRCCODE;
    qint64 LINKVIRTUALSEQUNITID;
    qint64 LINKVIRTUALSEQYSID;
    qint64 DEVSTATUSGROUPTYPE;

    DevStatusGroup()
        : DEVSTATUSGROUPID(0)
        , LINKUNITID(0)
        , SITEID(0)
        , BAYID(0)
        , LINKYSID(0)
        , FILECRCCODE(0)
        , LINKVIRTUALSEQUNITID(0)
        , LINKVIRTUALSEQYSID(0)
        , DEVSTATUSGROUPTYPE(0)
    {
    }
};

// 顺控设备态（对应 SEQDEVSTATUS 既有列）。
struct DevStatus {
    qint64 DEVSTATUSID;
    QString DEVSTATUSNAME;
    qint64 DEVSTATUSGROUPID;
    qint64 DEVSTATUSINGROUPNO;
    qint64 DEVSTATUSFORMULAID;

    DevStatus()
        : DEVSTATUSID(0)
        , DEVSTATUSGROUPID(0)
        , DEVSTATUSINGROUPNO(0)
        , DEVSTATUSFORMULAID(0)
    {
    }
};

// 顺控票项（对应 SEQCTRLTICKETITEM 既有列）。
struct SeqTicketItem {
    qint64 SEQCTRLTICKETITEMID;
    QString SEQCTRLTICKETITEMDESC;
    qint64 SEQCTRLTICKETID;
    qint64 SEQCTRLTICKETITEMNO;
    qint64 EXECUTECONDITIONID;
    qint64 CONFIRMCONDITIONID;
    qint64 DELAYTIME;         // 秒
    qint64 DEALERRORTYPE;
    qint64 DEVICEID;          // RTCONTROL.CTRLSIGNALID 或 ARPSET.YSSIGNALID
    qint64 OPERTYPE;          // 遥控：0=分/1=合/2=急停；定值区：目标区号
    qint64 STATUSBEFOREOPER;
    qint64 STATUSAFTEROPER;
    QString ADDITIONALINFO;
    qint64 ADDITIONALTYPE;    // StepActionType
    qint64 AFFIRMTIME;        // 确认判据超时（秒）
    QString ORIGNOPERTERM;

    SeqTicketItem()
        : SEQCTRLTICKETITEMID(0)
        , SEQCTRLTICKETID(0)
        , SEQCTRLTICKETITEMNO(0)
        , EXECUTECONDITIONID(0)
        , CONFIRMCONDITIONID(0)
        , DELAYTIME(0)
        , DEALERRORTYPE(ErrorAbort)
        , DEVICEID(0)
        , OPERTYPE(0)
        , STATUSBEFOREOPER(0)
        , STATUSAFTEROPER(0)
        , ADDITIONALTYPE(StepControl)
        , AFFIRMTIME(15)
    {
    }
};

// 顺控票（对应 SEQCTRLTICKET 既有列 + 已排序票项）。
struct SeqTicket {
    qint64 SEQCTRLTICKETID;
    QString SEQCTRLTICKETNAME;
    qint64 DEVSTATUSGROUPID;
    qint64 SOURCEDEVSTATEID;
    qint64 TARGETDEVSTATEID;
    qint64 ERROREXPID;
    qint64 DEALERRORTYPE;
    qint64 TICKETTYPE;
    qint64 OVERTIME;          // 整票超时（秒）
    qint64 SITEID;
    qint64 BAYID;
    qint64 LINKSEQYKID;       // 调度/虚装置触发遥控号
    qint64 MULTISRCTICKETPROPERTY;
    qint64 TICKETUSERPROPERTY;
    QVector<SeqTicketItem> items;

    SeqTicket()
        : SEQCTRLTICKETID(0)
        , DEVSTATUSGROUPID(0)
        , SOURCEDEVSTATEID(0)
        , TARGETDEVSTATEID(0)
        , ERROREXPID(0)
        , DEALERRORTYPE(ErrorAbort)
        , TICKETTYPE(TicketStandard)
        , OVERTIME(300)
        , SITEID(0)
        , BAYID(0)
        , LINKSEQYKID(0)
        , MULTISRCTICKETPROPERTY(0)
        , TICKETUSERPROPERTY(0)
    {
    }
};

// 保护定值区控制块元数据（对应 SGCBTABLE61850 + RTUNITINFO/CFGBAY/CFGSITE）。
struct SgcbMeta {
    qint64 id;
    qint64 deviceId;          // RTUNITINFO.UNITID
    qint64 modelId;
    QString ldName;           // 已做 SERVERNAME61850 -> IEDNAME 替换后的逻辑设备名
    QString sgcbName;         // 如 LLN0$SP$SGCB
    QString unitName;
    QString modelName;
    qint64 bayId;
    QString bayName;
    QString siteName;

    SgcbMeta()
        : id(0)
        , deviceId(0)
        , modelId(0)
        , bayId(0)
    {
    }
};

// 遥控/遥设目标点精简元数据（供顺控引擎判别目标表、关联遥信、SGCB 引用及审计填充）。
struct ControlMeta {
    qint64 signalId;
    qint64 targetKind;        // rtdb::SetpointTargetKind
    qint64 controlType;
    qint64 unitId;
    qint64 equipId;
    qint64 bayId;
    qint64 siteId;
    qint64 linkedYxId;        // RTDIGITAL.LINKCTRLID 反查出的状态遥信
    QString signalName;
    QString mmsVarName;       // 61850 控制或 $SP$SGCB$ActSG 引用
    QString unitName;
    QString modelName;
    qint64 modelId;
    QString bayName;
    QString siteName;

    ControlMeta()
        : signalId(0)
        , targetKind(rtdb::SetpointTargetControl)
        , controlType(0)
        , unitId(0)
        , equipId(0)
        , bayId(0)
        , siteId(0)
        , linkedYxId(0)
        , modelId(0)
    {
    }
};

// 从配置库加载的完整顺控静态目录。
struct SeqCatalog {
    QHash<qint64, DevStatusGroup> groups;
    QHash<qint64, DevStatus> statuses;
    QHash<qint64, SeqTicket> tickets;
    QHash<qint64, QString> scripts;       // RTSCRIPTEXPRESSINFO.SCRIPTID -> SCRIPTEXP
    QHash<qint64, ControlMeta> controls;  // RTCONTROL.CTRLSIGNALID -> meta
    QHash<qint64, ControlMeta> setpoints; // ARPSET.YSSIGNALID -> meta
    QHash<qint64, SgcbMeta> sgcbsByUnit;  // RTUNITINFO.UNITID -> SgcbMeta
    QHash<qint64, QString> siteNames;
    QHash<qint64, QString> bayNames;
};

struct SeqValidationIssue {
    bool isError;
    QString target;
    QString message;

    SeqValidationIssue() : isError(true) {}
    SeqValidationIssue(bool err, const QString& t, const QString& m)
        : isError(err), target(t), message(m)
    {
    }
};

// 顺控启动参数。
struct StartTicketRequest {
    qint64 ticketId;
    bool stepByStep;          // true=逐项等待 proceed，false=连续执行
    bool skipSourceCheck;     // 仅测试/特许人工覆写时用，默认 false
    bool useSbo;              // 遥控/定值区是否走选择->执行（默认 true）
    QString operatorName;
    QString supervisorName;
    QString origin;

    StartTicketRequest()
        : ticketId(0)
        , stepByStep(false)
        , skipSourceCheck(false)
        , useSbo(true)
        , operatorName(QStringLiteral("值班员"))
        , supervisorName()
        , origin(QStringLiteral("顺控服务"))
    {
    }
};

// 单次 IEC 61850 保护定值区切换请求（既可由顺控票步触发，也可独立调用）。
struct SettingGroupSwitchRequest {
    qint64 targetKind;        // rtdb::SetpointTargetArpSet 或 SetpointTargetControl
    qint64 targetSignalId;    // 指向 $SP$SGCB$ActSG 的 ARPSET.YSSIGNALID 或 RTCONTROL.CTRLSIGNALID
    quint32 targetGroup;      // 1..255
    quint32 oldGroup;         // 0 表示未知
    bool useSbo;              // true 时先 Select 校验 NumOfSG，再 Execute 写 ActSG + 回读返校
    QString operatorName;
    QString supervisorName;
    QString origin;

    SettingGroupSwitchRequest()
        : targetKind(rtdb::SetpointTargetArpSet)
        , targetSignalId(0)
        , targetGroup(1)
        , oldGroup(0)
        , useSbo(true)
        , operatorName(QStringLiteral("值班员"))
        , supervisorName()
        , origin(QStringLiteral("顺控定值区"))
    {
    }
};

// 模拟预演单项与整票结论。
struct RehearsalItemResult {
    qint64 itemNo;
    QString desc;
    bool passed;
    QString message;

    RehearsalItemResult() : itemNo(0), passed(false) {}
};

struct RehearsalReport {
    qint64 ticketId;
    QString ticketName;
    bool passed;
    qint64 failedItemNo;
    QString summary;
    QVector<RehearsalItemResult> items;

    RehearsalReport() : ticketId(0), passed(false), failedItemNo(0) {}
};

// 单步实时执行状态快照。
struct StepProgress {
    qint64 itemId;
    qint64 itemNo;
    QString desc;
    qint64 actionType;
    StepStatus status;
    QString message;

    StepProgress()
        : itemId(0)
        , itemNo(0)
        , actionType(StepControl)
        , status(StepStatus::Pending)
    {
    }
};

// 整票实时运行快照（供本机 JSON 接口与界面监视）。
struct ExecutionSnapshot {
    RunState state;
    bool isStandaloneSg;
    qint64 ticketId;
    QString ticketName;
    qint64 groupId;
    int currentStepIndex;
    qint64 startedAtUtcMs;
    qint64 finishedAtUtcMs;
    QString operatorName;
    QString supervisorName;
    QString message;
    QVector<StepProgress> steps;

    ExecutionSnapshot()
        : state(RunState::Idle)
        , isStandaloneSg(false)
        , ticketId(0)
        , groupId(0)
        , currentStepIndex(-1)
        , startedAtUtcMs(0)
        , finishedAtUtcMs(0)
    {
    }
};

// 定值区切换历史审计记录（对应 HTRLYSETTINGLOG 既有 20 列，零新列）。
struct RelaySettingLogEntry {
    QString siteName;
    qint64 bayId;
    QString bayName;
    qint64 unitId;
    QString unitName;
    qint64 modelId;
    QString modelName;
    qint64 defGroup;          // 目标定值区号
    QString defName;          // "定值区切换"
    QString defTypeName;      // "SGCB"
    QString defDetailName;    // SGCB MMS 引用
    QString settingDefValue;  // 新定值区号文本
    QString oldDefValue;      // 原定值区号文本
    QString operatorName;
    QString supervisorName;
    qint64 utcMs;

    RelaySettingLogEntry()
        : bayId(0)
        , unitId(0)
        , modelId(0)
        , defGroup(0)
        , defName(QStringLiteral("定值区切换"))
        , defTypeName(QStringLiteral("SGCB"))
        , utcMs(0)
    {
    }
};

// 顺控审计日志记录（写入 HTVQCLOG，与客户端告警窗无缝打通）。
struct SeqAuditLogEntry {
    qint64 siteId;
    QString siteName;
    qint64 deviceId;
    QString deviceName;
    QString tfUnitName;
    qint64 recType;           // 3=离散动作 / 4=闭锁中止 / 5=投退模式 / 7=异常
    qint64 actTactic;         // 8=顺控 / 9=定值区
    QString actResult;
    QString actSet;
    QString actInfoBefore;
    QString actInfoAfter;
    QString origStation;
    QString operatorName;
    QString supervisorName;
    qint64 utcMs;

    SeqAuditLogEntry()
        : siteId(-1)
        , deviceId(0)
        , recType(3)
        , actTactic(8)
        , utcMs(0)
    {
    }
};

// 工具函数：从 ADDITIONALINFO / OPERTYPE 解析定值区号（支持 "sg=2" / "group=2" / 纯整数 / 回退 OPERTYPE）。
inline quint32 parseSettingGroupNumber(const SeqTicketItem& item)
{
    const QString info = item.ADDITIONALINFO.trimmed();
    if (!info.isEmpty()) {
        const QStringList parts = info.split(QLatin1Char(';'));
        for (int i = 0; i < parts.size(); ++i) {
            const QString kv = parts.at(i).trimmed();
            const int eq = kv.indexOf(QLatin1Char('='));
            if (eq > 0) {
                const QString k = kv.left(eq).trimmed().toLower();
                if (k == QStringLiteral("sg") || k == QStringLiteral("group")
                    || k == QStringLiteral("actsg")) {
                    bool ok = false;
                    const uint v = kv.mid(eq + 1).trimmed().toUInt(&ok);
                    if (ok && v >= 1u && v <= 255u) {
                        return v;
                    }
                }
            } else {
                bool ok = false;
                const uint v = kv.toUInt(&ok);
                if (ok && v >= 1u && v <= 255u) {
                    return v;
                }
            }
        }
    }
    if (item.OPERTYPE >= 1 && item.OPERTYPE <= 255) {
        return static_cast<quint32>(item.OPERTYPE);
    }
    return 0u;
}

inline bool parseSetpointNumeric(const SeqTicketItem& item, double* out)
{
    if (out == nullptr) {
        return false;
    }
    const QString info = item.ADDITIONALINFO.trimmed();
    if (!info.isEmpty()) {
        const QStringList parts = info.split(QLatin1Char(';'));
        for (int i = 0; i < parts.size(); ++i) {
            const QString kv = parts.at(i).trimmed();
            const int eq = kv.indexOf(QLatin1Char('='));
            if (eq > 0) {
                const QString k = kv.left(eq).trimmed().toLower();
                if (k == QStringLiteral("val") || k == QStringLiteral("value")
                    || k == QStringLiteral("set")) {
                    bool ok = false;
                    const double v = kv.mid(eq + 1).trimmed().toDouble(&ok);
                    if (ok) {
                        *out = v;
                        return true;
                    }
                }
            } else {
                bool ok = false;
                const double v = kv.toDouble(&ok);
                if (ok) {
                    *out = v;
                    return true;
                }
            }
        }
    }
    *out = static_cast<double>(item.OPERTYPE);
    return true;
}

}  // namespace seqctrl
}  // namespace arp

#endif  // ARP_SEQCTRL_SEQ_TYPES_H
