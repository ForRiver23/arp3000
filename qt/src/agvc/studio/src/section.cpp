#include "arp/agvc/register_studio.h"

#include "arp/agvc/package.h"
#include "arp/agvc/store.h"
#include "arp/db/database.h"
#include "arp/scada/records.h"
#include "arp/studio/navigator_section.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/tool_bar.h"

#include <QAction>
#include <QCoreApplication>
#include <QFileDialog>
#include <QHash>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QSet>
#include <QTreeWidget>

#include <algorithm>

namespace arp {
namespace agvc {

namespace {

using studio::ConfigPage;
using studio::MessageLevel;
using studio::NavigatorSection;
using studio::NavigatorTree;
using studio::ParamChoice;
using studio::ParamKind;
using studio::ParamSource;
using studio::ParamSpec;
using studio::RecordGridSpec;
using studio::RecordPage;
using studio::RecordRow;
using studio::StudioContext;
using studio::StudioRegistry;
using studio::StudioStore;
using studio::TableDef;

const char kTrContext[] = "arp::agvc::AgvcStudio";

QString trAgvc(const char *source) {
    return QCoreApplication::translate(kTrContext, source);
}

QString moduleName() {
    return trAgvc("AGVC 控制组态");
}

QString keyOf(const QString &pageKey) {
    return pageKey.section(QLatin1Char(':'), 1);
}

bool setError(QString *error, const QString &message) {
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

qint64 readIntCell(const StudioStore *store, const QString &table, int row, const char *col,
                   qint64 fallback) {
    const QString text = store->cell(table, row, QString::fromLatin1(col)).trimmed();
    if (text.isEmpty()) {
        return fallback;
    }
    bool ok = false;
    const QString canon = studio::canonicalInteger(text, &ok);
    if (ok && !canon.isEmpty()) {
        const qint64 val = canon.toLongLong(&ok);
        if (ok) {
            return val;
        }
    }
    const double d = text.toDouble(&ok);
    return ok ? static_cast<qint64>(d) : fallback;
}

double readDoubleCell(const StudioStore *store, const QString &table, int row, const char *col,
                      double fallback) {
    const QString text = store->cell(table, row, QString::fromLatin1(col)).trimmed();
    if (text.isEmpty()) {
        return fallback;
    }
    bool ok = false;
    const double val = text.toDouble(&ok);
    return ok ? val : fallback;
}

QString formatReal(double value) {
    return QString::number(value, 'g', 10);
}

void setCell(const StudioStore *store, const QString &table, RecordRow *row, const char *col,
             const QString &val) {
    const int idx = store->columnIndex(table, QString::fromLatin1(col));
    if (idx >= 0 && idx < row->size()) {
        (*row)[idx] = val;
    }
}

ParamSpec makeText(const char *col, const QString &label, const QString &note = QString()) {
    ParamSpec s;
    s.column = QString::fromLatin1(col);
    s.label = label;
    s.kind = ParamKind::Text;
    s.note = note;
    return s;
}

ParamSpec makeReadOnly(const char *col, const QString &label) {
    ParamSpec s = makeText(col, label);
    s.kind = ParamKind::ReadOnly;
    s.readOnly = true;
    return s;
}

ParamSpec makeInt(const char *col, const QString &label, const QString &unit = QString()) {
    ParamSpec s = makeText(col, label);
    s.kind = ParamKind::Integer;
    s.unit = unit;
    return s;
}

ParamSpec makeRangedInt(const char *col, const QString &label, const QString &unit, qlonglong lo,
                        qlonglong hi) {
    ParamSpec s = makeInt(col, label, unit);
    s.hasRange = true;
    s.minimum = lo;
    s.maximum = hi;
    return s;
}

ParamSpec makeReal(const char *col, const QString &label, const QString &unit = QString()) {
    ParamSpec s = makeText(col, label);
    s.kind = ParamKind::Number;
    s.unit = unit;
    return s;
}

ParamSpec makeChoices(const char *col, const QString &label, const QVector<ParamChoice> &list) {
    ParamSpec s = makeText(col, label);
    s.kind = ParamKind::Choice;
    s.choices = list;
    return s;
}

QVector<ParamChoice> yesNoChoices(const QString &zeroText, const QString &oneText) {
    QVector<ParamChoice> out;
    ParamChoice c0;
    c0.value = QStringLiteral("0");
    c0.text = zeroText;
    ParamChoice c1;
    c1.value = QStringLiteral("1");
    c1.text = oneText;
    out.append(c0);
    out.append(c1);
    return out;
}

QVector<ParamChoice> adjustObjTypeChoices() {
    QVector<ParamChoice> out;
    out.append(ParamChoice{QStringLiteral("1"), trAgvc("新能源场站 AGC/AVC")});
    out.append(ParamChoice{QStringLiteral("2"), trAgvc("储能/微网 EMS")});
    out.append(ParamChoice{QStringLiteral("3"), trAgvc("风光储混合")});
    return out;
}

QVector<ParamChoice> unitKindChoices() {
    QVector<ParamChoice> out;
    out.append(ParamChoice{QStringLiteral("1"), trAgvc("逆变器/风机")});
    out.append(ParamChoice{QStringLiteral("2"), trAgvc("储能 PCS")});
    out.append(ParamChoice{QStringLiteral("3"), trAgvc("静止无功 SVG")});
    return out;
}

QVector<ParamChoice> targetKindChoices() {
    QVector<ParamChoice> out;
    out.append(ParamChoice{QStringLiteral("0"), trAgvc("RTCONTROL 遥调")});
    out.append(ParamChoice{QStringLiteral("1"), trAgvc("ARPSET 遥设")});
    return out;
}

QVector<ParamChoice> controlTypeChoices() {
    QVector<ParamChoice> out;
    out.append(ParamChoice{QStringLiteral("-1"), trAgvc("按前置绑定")});
    out.append(ParamChoice{QStringLiteral("4"), trAgvc("归一化设点")});
    out.append(ParamChoice{QStringLiteral("5"), trAgvc("标度化设点")});
    out.append(ParamChoice{QStringLiteral("6"), trAgvc("短浮点设点")});
    return out;
}

ParamSpec makePointChoice(const char *col, const QString &label, ParamSource src) {
    ParamSpec s = makeText(col, label);
    s.kind = ParamKind::Choice;
    s.source = src;
    s.choices.append(ParamChoice{QStringLiteral("0"), trAgvc("未配置")});
    return s;
}

ParamSpec makeSiteChoice(const char *col, const QString &label) {
    ParamSpec s = makeText(col, label);
    s.kind = ParamKind::Choice;
    s.source = ParamSource::Site;
    s.choices.append(ParamChoice{QStringLiteral("-1"), trAgvc("未指定厂站")});
    return s;
}

QVector<ParamSpec> objectFormSpecs() {
    QVector<ParamSpec> specs;
    specs << makeReadOnly("AGVCADJUSTOBJID", trAgvc("调节对象编号"));
    specs << makeText("AGVCADJUSTOBJNAME", trAgvc("调节对象名称"));
    specs << makeChoices("AGVCADJUSTOBJTYPE", trAgvc("调节对象类型"), adjustObjTypeChoices());
    specs << makeSiteChoice("AGVCSITEID", trAgvc("所属厂站"));
    specs << makeChoices("AGCISON", trAgvc("AGC 投入"),
                         yesNoChoices(trAgvc("退出"), trAgvc("投入")));
    specs << makeChoices("AVCISON", trAgvc("AVC 投入"),
                         yesNoChoices(trAgvc("退出"), trAgvc("投入")));
    specs << makeChoices("AGVCISDEBUG", trAgvc("调试演练模式"),
                         yesNoChoices(trAgvc("关闭（闭环可发令）"), trAgvc("开启（零物理发令）")));
    return specs;
}

QVector<ParamSpec> paramFormSpecs() {
    QVector<ParamSpec> specs;
    specs << makeText("SITENAME", trAgvc("厂站显示名"));
    specs << makeChoices("REMOTEMODE", trAgvc("控制权模式"),
                         yesNoChoices(trAgvc("就地（本站计划）"), trAgvc("远方（接受调度）")));
    specs << makePointChoice("GRIDPYCID", trAgvc("并网点有功遥测"), ParamSource::Analog);
    specs << makePointChoice("GRIDQYCID", trAgvc("并网点无功遥测"), ParamSource::Analog);
    specs << makePointChoice("GRIDVYCID", trAgvc("并网点电压遥测"), ParamSource::Analog);
    specs << makePointChoice("GRIDFREQYCID", trAgvc("并网点频率遥测"), ParamSource::Analog);
    specs << makePointChoice("GRIDBREAKERYXID", trAgvc("并网主开关遥信"), ParamSource::Digital);
    specs << makePointChoice("EMERGENCYSTOPYXID", trAgvc("急停联锁遥信"), ParamSource::Digital);
    specs << makePointChoice("BAYWFLOCKYXID", trAgvc("间隔五防闭锁遥信"), ParamSource::Digital);
    specs << makeRangedInt("DATABEATTIMEOUTMS", trAgvc("前置心跳超时"), QStringLiteral("ms"), 200,
                           60000);
    specs << makeRangedInt("SAMPLEMAXAGEMS", trAgvc("采样新鲜度上限"), QStringLiteral("ms"), 0,
                           600000);
    specs << makeRangedInt("SETPOINTTTLMS", trAgvc("自动遥调有效时长"), QStringLiteral("ms"), 200,
                           60000);

    QVector<ParamChoice> agcSrc;
    agcSrc.append(ParamChoice{QStringLiteral("0"), trAgvc("保持当前出力")});
    agcSrc.append(ParamChoice{QStringLiteral("1"), trAgvc("调度 104 目标")});
    agcSrc.append(ParamChoice{QStringLiteral("2"), trAgvc("本站计划目标")});
    specs << makeChoices("AGCTARGETSOURCE", trAgvc("AGC 目标来源"), agcSrc);

    QVector<ParamChoice> agcAlloc;
    agcAlloc.append(ParamChoice{QStringLiteral("0"), trAgvc("等裕度比例分配")});
    agcAlloc.append(ParamChoice{QStringLiteral("1"), trAgvc("按额定容量比例")});
    agcAlloc.append(ParamChoice{QStringLiteral("2"), trAgvc("按优先级顺序")});
    specs << makeChoices("AGCALLOCPOLICY", trAgvc("AGC 分配策略"), agcAlloc);

    specs << makeReal("AGCSCHEDULETARGETMW", trAgvc("AGC 本站计划目标"), QStringLiteral("MW"));
    specs << makeReal("AGCPMINSTATIONMW", trAgvc("全站有功下限"), QStringLiteral("MW"));
    specs << makeReal("AGCPMAXSTATIONMW", trAgvc("全站有功上限"), QStringLiteral("MW"));
    specs << makeReal("AGCDEADBANDMW", trAgvc("AGC 调节死区"), QStringLiteral("MW"));
    specs << makeReal("AGCRAMPMWPERMIN", trAgvc("AGC 斜坡速率"), QStringLiteral("MW/min"));
    specs << makeReal("AGCKP", trAgvc("AGC 比例系数 Kp"));
    specs << makeReal("AGCKI", trAgvc("AGC 积分系数 Ki"));
    specs << makeReal("AGCINTEGRALLIMITMW", trAgvc("AGC 积分限幅"), QStringLiteral("MW"));
    specs << makeRangedInt("AGCPERIODMS", trAgvc("AGC 调节周期"), QStringLiteral("ms"), 100,
                           60000);

    QVector<ParamChoice> avcMode;
    avcMode.append(ParamChoice{QStringLiteral("0"), trAgvc("母线电压模式 (kV)")});
    avcMode.append(ParamChoice{QStringLiteral("1"), trAgvc("并网点无功模式 (Mvar)")});
    avcMode.append(ParamChoice{QStringLiteral("2"), trAgvc("功率因数模式 (cosφ)")});
    specs << makeChoices("AVCMODE", trAgvc("AVC 控制模式"), avcMode);

    QVector<ParamChoice> pqPolicy;
    pqPolicy.append(ParamChoice{QStringLiteral("0"), trAgvc("有功优先")});
    pqPolicy.append(ParamChoice{QStringLiteral("1"), trAgvc("电压紧急越限让渡有功")});
    specs << makeChoices("AVCPQPOLICY", trAgvc("有功无功冲突策略"), pqPolicy);

    specs << makeReal("AVCTARGETVOLTAGEKV", trAgvc("目标母线电压"), QStringLiteral("kV"));
    specs << makeReal("AVCTARGETREACTIVEMVAR", trAgvc("目标并网点无功"), QStringLiteral("Mvar"));
    specs << makeReal("AVCTARGETPOWERFACTOR", trAgvc("目标功率因数"));
    specs << makeReal("AVCVMINKV", trAgvc("母线电压下限"), QStringLiteral("kV"));
    specs << makeReal("AVCVMAXKV", trAgvc("母线电压上限"), QStringLiteral("kV"));
    specs << makeReal("AVCVEMERGLOWKV", trAgvc("紧急电压下限"), QStringLiteral("kV"));
    specs << makeReal("AVCVEMERGHIGHKV", trAgvc("紧急电压上限"), QStringLiteral("kV"));
    specs << makeReal("AVCQMINSTATIONMVAR", trAgvc("全站无功下限"), QStringLiteral("Mvar"));
    specs << makeReal("AVCQMAXSTATIONMVAR", trAgvc("全站无功上限"), QStringLiteral("Mvar"));
    specs << makeReal("AVCVDEADBANDKV", trAgvc("母线电压死区"), QStringLiteral("kV"));
    specs << makeReal("AVCQDEADBANDMVAR", trAgvc("无功调节死区"), QStringLiteral("Mvar"));
    specs << makeReal("AVCPFDEADBAND", trAgvc("功率因数死区"));
    specs << makeReal("AVCVGAINMVARPERKV", trAgvc("电压无功换算增益"), QStringLiteral("Mvar/kV"));
    specs << makeReal("AVCKP", trAgvc("AVC 比例系数 Kp"));
    specs << makeReal("AVCKI", trAgvc("AVC 积分系数 Ki"));
    specs << makeReal("AVCINTEGRALLIMITMVAR", trAgvc("AVC 积分限幅"), QStringLiteral("Mvar"));
    specs << makeReal("AVCSVGRESERVERATIO", trAgvc("SVG 裕度置换阈值"), QStringLiteral("0~1"));
    specs << makeReal("AVCSVGTRANSFERSTEPMVAR", trAgvc("SVG 置换单步量"), QStringLiteral("Mvar"));
    specs << makeRangedInt("AVCPERIODMS", trAgvc("AVC 调节周期"), QStringLiteral("ms"), 100,
                           60000);

    QVector<ParamChoice> pfrMode;
    pfrMode.append(ParamChoice{QStringLiteral("0"), trAgvc("关闭")});
    pfrMode.append(ParamChoice{QStringLiteral("1"), trAgvc("外部快频装置协调")});
    pfrMode.append(ParamChoice{QStringLiteral("2"), trAgvc("软件快环下垂（高速 PCS）")});
    specs << makeChoices("PFRMODE", trAgvc("一次调频模式"), pfrMode);
    specs << makeReal("PFRNOMINALFREQHZ", trAgvc("额定电网频率"), QStringLiteral("Hz"));
    specs << makeReal("PFRDEADBANDHZ", trAgvc("一次调频死区"), QStringLiteral("Hz"));
    specs << makeReal("PFRDROOPRATIO", trAgvc("一次调频调差系数"));
    specs << makeReal("PFRMAXDELTAPMW", trAgvc("一次调频最大调节量"), QStringLiteral("MW"));
    specs << makePointChoice("PFREXTERNALACTIVEYXID", trAgvc("外部快频动作遥信"),
                             ParamSource::Digital);
    specs << makeRangedInt("PFRSOFTWAREPERIODMS", trAgvc("软件快环周期"), QStringLiteral("ms"), 20,
                           1000);
    return specs;
}

QVector<ParamSpec> virtualFormSpecs() {
    QVector<ParamSpec> specs;
    specs << makePointChoice("VIRTUALUNITID", trAgvc("所属虚装置"), ParamSource::Unit);
    specs << makeChoices("AGCTARGETKIND", trAgvc("AGC 调度目标表类"), targetKindChoices());
    specs << makeInt("AGCTARGETCMDID", trAgvc("AGC 调度目标命令点号"));
    specs << makeChoices("AVCTARGETKIND", trAgvc("AVC 调度目标表类"), targetKindChoices());
    specs << makeInt("AVCTARGETCMDID", trAgvc("AVC 调度目标命令点号"));
    specs << makePointChoice("AGCENABLECMDID", trAgvc("AGC 投退命令点"), ParamSource::Control);
    specs << makePointChoice("AVCENABLECMDID", trAgvc("AVC 投退命令点"), ParamSource::Control);
    specs << makePointChoice("DEBUGMODECMDID", trAgvc("调试模式命令点"), ParamSource::Control);
    specs << makePointChoice("REMOTEMODECMDID", trAgvc("远方就地命令点"), ParamSource::Control);
    specs << makePointChoice("ACTIVEPTARGETYCID", trAgvc("生效有功目标遥测"), ParamSource::Analog);
    specs << makePointChoice("ACTIVEQTARGETYCID", trAgvc("生效无功目标遥测"), ParamSource::Analog);
    specs << makePointChoice("PCAPMAXYCID", trAgvc("可调有功上限遥测"), ParamSource::Analog);
    specs << makePointChoice("PCAPMINYCID", trAgvc("可调有功下限遥测"), ParamSource::Analog);
    specs << makePointChoice("QCAPMAXYCID", trAgvc("可调无功上限遥测"), ParamSource::Analog);
    specs << makePointChoice("QCAPMINYCID", trAgvc("可调无功下限遥测"), ParamSource::Analog);
    specs << makePointChoice("AGCINTEGRALYCID", trAgvc("AGC 积分返送遥测"), ParamSource::Analog);
    specs << makePointChoice("AVCINTEGRALYCID", trAgvc("AVC 积分返送遥测"), ParamSource::Analog);
    specs << makePointChoice("AGCRAMPEDYCID", trAgvc("AGC 斜坡返送遥测"), ParamSource::Analog);
    specs << makePointChoice("LOCKMASKYCID", trAgvc("闭锁诊断位字遥测"), ParamSource::Analog);
    specs << makePointChoice("PACKAGECRCYCID", trAgvc("策略 CRC32 返送遥测"), ParamSource::Analog);
    specs << makePointChoice("AGCONYXID", trAgvc("AGC 投入返送遥信"), ParamSource::Digital);
    specs << makePointChoice("AVCONYXID", trAgvc("AVC 投入返送遥信"), ParamSource::Digital);
    specs << makePointChoice("REMOTEYXID", trAgvc("远方模式返送遥信"), ParamSource::Digital);
    specs << makePointChoice("DEBUGYXID", trAgvc("调试状态返送遥信"), ParamSource::Digital);
    specs << makePointChoice("LOCKEDYXID", trAgvc("闭锁状态返送遥信"), ParamSource::Digital);
    return specs;
}

RecordRow buildParamRow(const StudioStore *store, const ObjectPackage &pkg) {
    const QString table = QStringLiteral("CFGAGVCPARAM");
    RecordRow r = store->blankRow(table);
    setCell(store, table, &r, "AGVCADJUSTOBJID", QString::number(pkg.objectId));
    setCell(store, table, &r, "SITENAME", pkg.siteName);
    setCell(store, table, &r, "REMOTEMODE", QString::number(pkg.remoteMode ? 1 : 0));
    setCell(store, table, &r, "GRIDPYCID", QString::number(pkg.gridPYcId));
    setCell(store, table, &r, "GRIDQYCID", QString::number(pkg.gridQYcId));
    setCell(store, table, &r, "GRIDVYCID", QString::number(pkg.gridVYcId));
    setCell(store, table, &r, "GRIDFREQYCID", QString::number(pkg.gridFreqYcId));
    setCell(store, table, &r, "GRIDBREAKERYXID", QString::number(pkg.gridBreakerYxId));
    setCell(store, table, &r, "EMERGENCYSTOPYXID", QString::number(pkg.emergencyStopYxId));
    setCell(store, table, &r, "BAYWFLOCKYXID", QString::number(pkg.bayWfLockYxId));
    setCell(store, table, &r, "DATABEATTIMEOUTMS", QString::number(pkg.dataBeatTimeoutMs));
    setCell(store, table, &r, "SAMPLEMAXAGEMS", QString::number(pkg.sampleMaxAgeMs));
    setCell(store, table, &r, "SETPOINTTTLMS", QString::number(pkg.setpointTtlMs));
    setCell(store, table, &r, "AGCTARGETSOURCE",
            QString::number(static_cast<int>(pkg.agc.targetSource)));
    setCell(store, table, &r, "AGCALLOCPOLICY",
            QString::number(static_cast<int>(pkg.agc.allocPolicy)));
    setCell(store, table, &r, "AGCSCHEDULETARGETMW", formatReal(pkg.agc.scheduleTargetMw));
    setCell(store, table, &r, "AGCPMINSTATIONMW", formatReal(pkg.agc.pMinStationMw));
    setCell(store, table, &r, "AGCPMAXSTATIONMW", formatReal(pkg.agc.pMaxStationMw));
    setCell(store, table, &r, "AGCDEADBANDMW", formatReal(pkg.agc.deadbandMw));
    setCell(store, table, &r, "AGCRAMPMWPERMIN", formatReal(pkg.agc.rampMwPerMin));
    setCell(store, table, &r, "AGCKP", formatReal(pkg.agc.kp));
    setCell(store, table, &r, "AGCKI", formatReal(pkg.agc.ki));
    setCell(store, table, &r, "AGCINTEGRALLIMITMW", formatReal(pkg.agc.integralLimitMw));
    setCell(store, table, &r, "AGCPERIODMS", QString::number(pkg.agc.periodMs));
    setCell(store, table, &r, "AVCMODE", QString::number(static_cast<int>(pkg.avc.mode)));
    setCell(store, table, &r, "AVCPQPOLICY", QString::number(static_cast<int>(pkg.avc.pqPolicy)));
    setCell(store, table, &r, "AVCTARGETVOLTAGEKV", formatReal(pkg.avc.targetVoltageKv));
    setCell(store, table, &r, "AVCTARGETREACTIVEMVAR", formatReal(pkg.avc.targetReactiveMvar));
    setCell(store, table, &r, "AVCTARGETPOWERFACTOR", formatReal(pkg.avc.targetPowerFactor));
    setCell(store, table, &r, "AVCVMINKV", formatReal(pkg.avc.vMinKv));
    setCell(store, table, &r, "AVCVMAXKV", formatReal(pkg.avc.vMaxKv));
    setCell(store, table, &r, "AVCVEMERGLOWKV", formatReal(pkg.avc.vEmergLowKv));
    setCell(store, table, &r, "AVCVEMERGHIGHKV", formatReal(pkg.avc.vEmergHighKv));
    setCell(store, table, &r, "AVCQMINSTATIONMVAR", formatReal(pkg.avc.qMinStationMvar));
    setCell(store, table, &r, "AVCQMAXSTATIONMVAR", formatReal(pkg.avc.qMaxStationMvar));
    setCell(store, table, &r, "AVCVDEADBANDKV", formatReal(pkg.avc.vDeadbandKv));
    setCell(store, table, &r, "AVCQDEADBANDMVAR", formatReal(pkg.avc.qDeadbandMvar));
    setCell(store, table, &r, "AVCPFDEADBAND", formatReal(pkg.avc.pfDeadband));
    setCell(store, table, &r, "AVCVGAINMVARPERKV", formatReal(pkg.avc.vGainMvarPerKv));
    setCell(store, table, &r, "AVCKP", formatReal(pkg.avc.kp));
    setCell(store, table, &r, "AVCKI", formatReal(pkg.avc.ki));
    setCell(store, table, &r, "AVCINTEGRALLIMITMVAR", formatReal(pkg.avc.integralLimitMvar));
    setCell(store, table, &r, "AVCSVGRESERVERATIO", formatReal(pkg.avc.svgReserveRatio));
    setCell(store, table, &r, "AVCSVGTRANSFERSTEPMVAR", formatReal(pkg.avc.svgTransferStepMvar));
    setCell(store, table, &r, "AVCPERIODMS", QString::number(pkg.avc.periodMs));
    setCell(store, table, &r, "PFRMODE", QString::number(static_cast<int>(pkg.pfr.mode)));
    setCell(store, table, &r, "PFRNOMINALFREQHZ", formatReal(pkg.pfr.nominalFreqHz));
    setCell(store, table, &r, "PFRDEADBANDHZ", formatReal(pkg.pfr.deadbandHz));
    setCell(store, table, &r, "PFRDROOPRATIO", formatReal(pkg.pfr.droopRatio));
    setCell(store, table, &r, "PFRMAXDELTAPMW", formatReal(pkg.pfr.maxDeltaPMw));
    setCell(store, table, &r, "PFREXTERNALACTIVEYXID", QString::number(pkg.pfr.externalActiveYxId));
    setCell(store, table, &r, "PFRSOFTWAREPERIODMS", QString::number(pkg.pfr.softwarePeriodMs));
    return r;
}

RecordRow buildVirtualRow(const StudioStore *store, qint64 objectId, const VirtualPointMap &vp) {
    const QString table = QStringLiteral("CFGAGVCVIRTUAL");
    RecordRow r = store->blankRow(table);
    setCell(store, table, &r, "AGVCADJUSTOBJID", QString::number(objectId));
    setCell(store, table, &r, "VIRTUALUNITID", QString::number(vp.virtualUnitId));
    setCell(store, table, &r, "AGCTARGETKIND", QString::number(vp.agcTargetKind));
    setCell(store, table, &r, "AGCTARGETCMDID", QString::number(vp.agcTargetCmdId));
    setCell(store, table, &r, "AVCTARGETKIND", QString::number(vp.avcTargetKind));
    setCell(store, table, &r, "AVCTARGETCMDID", QString::number(vp.avcTargetCmdId));
    setCell(store, table, &r, "AGCENABLECMDID", QString::number(vp.agcEnableCmdId));
    setCell(store, table, &r, "AVCENABLECMDID", QString::number(vp.avcEnableCmdId));
    setCell(store, table, &r, "DEBUGMODECMDID", QString::number(vp.debugModeCmdId));
    setCell(store, table, &r, "REMOTEMODECMDID", QString::number(vp.remoteModeCmdId));
    setCell(store, table, &r, "ACTIVEPTARGETYCID", QString::number(vp.activePTargetYcId));
    setCell(store, table, &r, "ACTIVEQTARGETYCID", QString::number(vp.activeQTargetYcId));
    setCell(store, table, &r, "PCAPMAXYCID", QString::number(vp.pCapMaxYcId));
    setCell(store, table, &r, "PCAPMINYCID", QString::number(vp.pCapMinYcId));
    setCell(store, table, &r, "QCAPMAXYCID", QString::number(vp.qCapMaxYcId));
    setCell(store, table, &r, "QCAPMINYCID", QString::number(vp.qCapMinYcId));
    setCell(store, table, &r, "AGCINTEGRALYCID", QString::number(vp.agcIntegralYcId));
    setCell(store, table, &r, "AVCINTEGRALYCID", QString::number(vp.avcIntegralYcId));
    setCell(store, table, &r, "AGCRAMPEDYCID", QString::number(vp.agcRampedYcId));
    setCell(store, table, &r, "LOCKMASKYCID", QString::number(vp.lockMaskYcId));
    setCell(store, table, &r, "PACKAGECRCYCID", QString::number(vp.packageCrcYcId));
    setCell(store, table, &r, "AGCONYXID", QString::number(vp.agcOnYxId));
    setCell(store, table, &r, "AVCONYXID", QString::number(vp.avcOnYxId));
    setCell(store, table, &r, "REMOTEYXID", QString::number(vp.remoteYxId));
    setCell(store, table, &r, "DEBUGYXID", QString::number(vp.debugYxId));
    setCell(store, table, &r, "LOCKEDYXID", QString::number(vp.lockedYxId));
    return r;
}

RecordRow buildUnitRow(const StudioStore *store, const QString &rowId, qint64 objectId, int seqNo,
                       const UnitConfig &u) {
    const QString table = QStringLiteral("CFGAGVCUNIT");
    RecordRow r = store->blankRow(table);
    setCell(store, table, &r, "ID", rowId);
    setCell(store, table, &r, "AGVCADJUSTOBJID", QString::number(objectId));
    setCell(store, table, &r, "SEQNO", QString::number(seqNo));
    setCell(store, table, &r, "UNITID", QString::number(u.unitId));
    setCell(store, table, &r, "EQUIPID", QString::number(u.equipId));
    setCell(store, table, &r, "BAYID", QString::number(u.bayId));
    setCell(store, table, &r, "SITEID", QString::number(u.siteId));
    setCell(store, table, &r, "UNITNAME", u.name);
    setCell(store, table, &r, "UNITKIND", QString::number(static_cast<int>(u.kind)));
    setCell(store, table, &r, "PRIORITY", QString::number(u.priority));
    setCell(store, table, &r, "ENABLED", QString::number(u.enabled ? 1 : 0));
    setCell(store, table, &r, "FASTETHERNETPCS", QString::number(u.fastEthernetPcs ? 1 : 0));
    setCell(store, table, &r, "PMEASYCID", QString::number(u.pMeasYcId));
    setCell(store, table, &r, "QMEASYCID", QString::number(u.qMeasYcId));
    setCell(store, table, &r, "ONLINEYXID", QString::number(u.onlineYxId));
    setCell(store, table, &r, "COMMFAULTYXID", QString::number(u.commFaultYxId));
    setCell(store, table, &r, "LOCALLOCKYXID", QString::number(u.localLockYxId));
    setCell(store, table, &r, "PSETTARGETKIND", QString::number(u.pSetTargetKind));
    setCell(store, table, &r, "PSETTARGETID", QString::number(u.pSetTargetId));
    setCell(store, table, &r, "PSETCONTROLTYPE", QString::number(u.pSetControlType));
    setCell(store, table, &r, "QSETTARGETKIND", QString::number(u.qSetTargetKind));
    setCell(store, table, &r, "QSETTARGETID", QString::number(u.qSetTargetId));
    setCell(store, table, &r, "QSETCONTROLTYPE", QString::number(u.qSetControlType));
    setCell(store, table, &r, "PRATED", formatReal(u.pRated));
    setCell(store, table, &r, "PMIN", formatReal(u.pMin));
    setCell(store, table, &r, "PMAX", formatReal(u.pMax));
    setCell(store, table, &r, "QMIN", formatReal(u.qMin));
    setCell(store, table, &r, "QMAX", formatReal(u.qMax));
    setCell(store, table, &r, "SRATED", formatReal(u.sRated));
    setCell(store, table, &r, "PDEADBAND", formatReal(u.pDeadband));
    setCell(store, table, &r, "QDEADBAND", formatReal(u.qDeadband));
    return r;
}

ValidationCatalog buildCatalogFromStore(const StudioStore *store) {
    ValidationCatalog cat;
    if (store == nullptr) {
        return cat;
    }
    const QString ycTable = QStringLiteral("RTANALOG");
    for (int r = 0; r < store->rowCount(ycTable); ++r) {
        const qint64 id = readIntCell(store, ycTable, r, "YCSIGNALID", 0);
        const qint64 calcId = readIntCell(store, ycTable, r, "CALCID", 0);
        if (id > 0) {
            cat.analogIds.push_back(id);
            if (calcId > 0) {
                cat.calcAnalogIds.push_back(id);
            }
        }
    }
    const QString yxTable = QStringLiteral("RTDIGITAL");
    for (int r = 0; r < store->rowCount(yxTable); ++r) {
        const qint64 id = readIntCell(store, yxTable, r, "YXSIGNALID", 0);
        const qint64 calcId = readIntCell(store, yxTable, r, "CALCID", 0);
        if (id > 0) {
            cat.digitalIds.push_back(id);
            if (calcId > 0) {
                cat.calcDigitalIds.push_back(id);
            }
        }
    }
    const QString ysTable = QStringLiteral("ARPSET");
    for (int r = 0; r < store->rowCount(ysTable); ++r) {
        const qint64 id = readIntCell(store, ysTable, r, "YSSIGNALID", 0);
        if (id > 0) {
            cat.arpSetIds.push_back(id);
        }
    }
    const QString ykTable = QStringLiteral("RTCONTROL");
    for (int r = 0; r < store->rowCount(ykTable); ++r) {
        const qint64 id = readIntCell(store, ykTable, r, "CTRLSIGNALID", 0);
        const qint64 ctrlType = readIntCell(store, ykTable, r, "CONTROLTYPE", 0);
        if (id > 0) {
            cat.controlIds.push_back(id);
            cat.controlTypes.push_back(ctrlType);
        }
    }
    cat.populated = !cat.analogIds.isEmpty() || !cat.digitalIds.isEmpty()
                    || !cat.arpSetIds.isEmpty() || !cat.controlIds.isEmpty();
    return cat;
}

QString issueObjectKey(const QString &field, const QVector<QString> &unitRowIds) {
    if (field.startsWith(QLatin1String("units["))) {
        const int close = field.indexOf(QLatin1Char(']'));
        if (close > 6) {
            bool ok = false;
            const int idx = field.mid(6, close - 6).toInt(&ok);
            if (ok && idx >= 0 && idx < unitRowIds.size()) {
                return QStringLiteral("CFGAGVCUNIT:") + unitRowIds.at(idx);
            }
        }
        return QStringLiteral("CFGAGVCUNIT:");
    }
    if (field.startsWith(QLatin1String("virtualPoints."))) {
        const QString sub = field.mid(14).toUpper();
        return QStringLiteral("CFGAGVCVIRTUAL#") + sub;
    }
    if (field == QLatin1String("objectId")) {
        return QStringLiteral("AGVCADJUSTOBJ#AGVCADJUSTOBJID");
    }
    if (field == QLatin1String("units")) {
        return QStringLiteral("CFGAGVCUNIT:");
    }
    QString col = field;
    col.remove(QLatin1Char('.'));
    return QStringLiteral("CFGAGVCPARAM#") + col.toUpper();
}

QVector<studio::ValidationIssue> validateSingleObject(const StudioStore *store, qint64 objectId,
                                                      const ValidationCatalog &catalog) {
    QVector<studio::ValidationIssue> out;
    const QString objIdStr = QString::number(objectId);
    const QString pageKey = QStringLiteral("agvc.object:") + objIdStr;
    ObjectPackage pkg;
    QString err;
    if (!buildObjectPackageFromStore(store, objectId, &pkg, &err)) {
        studio::ValidationIssue iss;
        iss.level = MessageLevel::Error;
        iss.ruleId = QStringLiteral("AGVC.LOAD");
        iss.module = moduleName();
        iss.text = err;
        iss.pageKey = pageKey;
        iss.objectKey = QStringLiteral("AGVCADJUSTOBJ:") + objIdStr;
        out.append(iss);
        return out;
    }

    struct OrderedUnitId {
        qint64 seqNo;
        qint64 unitId;
        qint64 rowId;
        QString rowIdStr;
    };
    QVector<OrderedUnitId> ordered;
    const QString uTable = QStringLiteral("CFGAGVCUNIT");
    for (int r = 0; r < store->rowCount(uTable); ++r) {
        if (readIntCell(store, uTable, r, "AGVCADJUSTOBJID", -1) != objectId) {
            continue;
        }
        OrderedUnitId item;
        item.seqNo = readIntCell(store, uTable, r, "SEQNO", 0);
        item.unitId = readIntCell(store, uTable, r, "UNITID", 0);
        item.rowId = readIntCell(store, uTable, r, "ID", 0);
        item.rowIdStr = store->primaryKeyOf(uTable, r);
        ordered.append(item);
    }
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const OrderedUnitId &a, const OrderedUnitId &b) {
                         if (a.seqNo != b.seqNo) {
                             return a.seqNo < b.seqNo;
                         }
                         if (a.unitId != b.unitId) {
                             return a.unitId < b.unitId;
                         }
                         return a.rowId < b.rowId;
                     });
    QVector<QString> unitRowIds;
    for (int i = 0; i < ordered.size(); ++i) {
        unitRowIds.append(ordered.at(i).rowIdStr);
    }

    QVector<ValidationIssue> pkgIssues;
    PackageValidator::validate(pkg, catalog, &pkgIssues);
    for (int i = 0; i < pkgIssues.size(); ++i) {
        const ValidationIssue &src = pkgIssues.at(i);
        studio::ValidationIssue dst;
        dst.level = src.isError ? MessageLevel::Error : MessageLevel::Warning;
        dst.ruleId = QStringLiteral("AGVC.CFG");
        dst.module = moduleName();
        dst.text = trAgvc("调节对象 %1（%2）%3：%4")
                       .arg(objIdStr, pkg.objectName, src.field, src.message);
        dst.pageKey = pageKey;
        dst.objectKey = issueObjectKey(src.field, unitRowIds);
        out.append(dst);
    }
    return out;
}

QString objectCaption(const StudioStore *store, const QString &id) {
    const int row =
        store->findRow(QStringLiteral("AGVCADJUSTOBJ"), QStringLiteral("AGVCADJUSTOBJID"), id);
    if (row < 0) {
        return id;
    }
    const QString name =
        store->cell(QStringLiteral("AGVCADJUSTOBJ"), row, QStringLiteral("AGVCADJUSTOBJNAME"))
            .trimmed();
    return name.isEmpty() ? id : QStringLiteral("%1  %2").arg(id, name);
}

bool ensureCompanionRowsInBatch(StudioStore *store, qint64 objectId, QString *error) {
    const QString idStr = QString::number(objectId);
    const QString objTable = QStringLiteral("AGVCADJUSTOBJ");
    const int objRow = store->findRow(objTable, QStringLiteral("AGVCADJUSTOBJID"), idStr);
    if (objRow < 0) {
        return true;
    }

    const QString pTable = QStringLiteral("CFGAGVCPARAM");
    const QString vTable = QStringLiteral("CFGAGVCVIRTUAL");
    const bool hasParam = (store->findRow(pTable, QStringLiteral("AGVCADJUSTOBJID"), idStr) >= 0);
    const bool hasVirtual = (store->findRow(vTable, QStringLiteral("AGVCADJUSTOBJID"), idStr) >= 0);
    if (hasParam && hasVirtual) {
        return true;
    }

    ObjectPackage seed;
    bool fromLegacy = false;
    const qint64 fileCfgInfoId = readIntCell(store, objTable, objRow, "FILECFGINFOID", 0);
    if (fileCfgInfoId > 0) {
        if (!store->dbBacked() || store->database() == nullptr || !store->database()->isOpen()) {
            return setError(
                error,
                trAgvc("调节对象 %1 引用存量策略包 FILEID=%2，当前未连接配置库，禁止以空白默认参数覆盖")
                    .arg(objectId)
                    .arg(fileCfgInfoId));
        }
        if (!Store::loadLegacyPackageByFileId(store->database(), objectId, fileCfgInfoId, &seed,
                                              error)) {
            return false;
        }
        fromLegacy = true;
        seed.objectId = objectId;
        if (seed.siteId <= 0) {
            seed.siteId = readIntCell(store, objTable, objRow, "AGVCSITEID", -1);
        }
        if (seed.siteName.isEmpty() && seed.siteId > 0) {
            const int sRow = store->findRow(QStringLiteral("CFGSITE"), QStringLiteral("SITEID"),
                                            QString::number(seed.siteId));
            if (sRow >= 0) {
                seed.siteName =
                    store->cell(QStringLiteral("CFGSITE"), sRow, QStringLiteral("SITENAME"))
                        .trimmed();
            }
        }
    } else {
        seed.objectId = objectId;
        seed.siteId = readIntCell(store, objTable, objRow, "AGVCSITEID", -1);
        if (seed.siteId > 0) {
            const int sRow = store->findRow(QStringLiteral("CFGSITE"), QStringLiteral("SITEID"),
                                            QString::number(seed.siteId));
            if (sRow >= 0) {
                seed.siteName =
                    store->cell(QStringLiteral("CFGSITE"), sRow, QStringLiteral("SITENAME"))
                        .trimmed();
            }
        }
    }

    if (!hasParam) {
        if (!store->insertRow(pTable, buildParamRow(store, seed), error)) {
            return false;
        }
    }
    if (!hasVirtual) {
        if (!store->insertRow(vTable, buildVirtualRow(store, objectId, seed.virtualPoints),
                              error)) {
            return false;
        }
    }
    if (fromLegacy && !seed.units.isEmpty()) {
        const QString uTable = QStringLiteral("CFGAGVCUNIT");
        bool hasUnits = false;
        for (int r = 0; r < store->rowCount(uTable); ++r) {
            if (readIntCell(store, uTable, r, "AGVCADJUSTOBJID", -1) == objectId) {
                hasUnits = true;
                break;
            }
        }
        if (!hasUnits) {
            QStringList usedIds;
            for (int i = 0; i < seed.units.size(); ++i) {
                const QString newRowId = store->suggestId(uTable, usedIds);
                usedIds.append(newRowId);
                if (!store->insertRow(
                        uTable, buildUnitRow(store, newRowId, objectId, i, seed.units.at(i)),
                        error)) {
                    return false;
                }
            }
        }
    }
    return true;
}

class AgvcNavigator : public NavigatorTree {
public:
    AgvcNavigator(StudioContext *context, QWidget *parent)
        : NavigatorTree(context, parent), m_context(context) {
        setObjectName(QStringLiteral("nav.agvc"));
        connect(context->store(), &StudioStore::changed, this, [this]() { rebuild(); });
        connect(this, &NavigatorTree::contextMenuRequested, this,
                [this](QTreeWidgetItem *item, const QPoint &pos) { showMenu(item, pos); });
        rebuild();
        for (int i = 0; i < tree()->topLevelItemCount(); ++i) {
            tree()->topLevelItem(i)->setExpanded(true);
        }
    }

private:
    void rebuild() {
        StudioStore *store = m_context->store();
        beginRebuild();
        QTreeWidgetItem *root =
            addNode(nullptr, trAgvc("调节对象"), QStringLiteral("agvc.objects"),
                    QStringLiteral("agvc.root.objects"));
        const QString objTable = QStringLiteral("AGVCADJUSTOBJ");
        for (int r = 0; r < store->rowCount(objTable); ++r) {
            const QString id = store->cell(objTable, r, QStringLiteral("AGVCADJUSTOBJID"));
            addNode(root, objectCaption(store, id), QStringLiteral("agvc.object:") + id);
        }
        endRebuild();
    }

    void showMenu(QTreeWidgetItem *item, const QPoint &pos) {
        if (item == nullptr || !m_context->canEdit()) {
            return;
        }
        const QString pageKey = item->data(0, Qt::UserRole).toString();
        QMenu menu(this);
        if (pageKey == QLatin1String("agvc.objects")) {
            QAction *addAct = menu.addAction(trAgvc("新建调节对象…"));
            connect(addAct, &QAction::triggered, this, [this]() { createNewObject(); });
        } else if (pageKey.startsWith(QLatin1String("agvc.object:"))) {
            const qint64 objectId = keyOf(pageKey).toLongLong();
            QAction *addAct = menu.addAction(trAgvc("新建调节对象…"));
            connect(addAct, &QAction::triggered, this, [this]() { createNewObject(); });
            menu.addSeparator();
            QAction *delAct = menu.addAction(trAgvc("删除调节对象"));
            connect(delAct, &QAction::triggered, this, [this, objectId]() {
                confirmDeleteObject(objectId);
            });
        }
        if (!menu.isEmpty()) {
            menu.exec(pos);
        }
    }

    void createNewObject() {
        StudioStore *store = m_context->store();
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, trAgvc("新建 AGVC 调节对象"), trAgvc("调节对象名称："), QLineEdit::Normal,
            trAgvc("新能源场站 AGVC"), &ok);
        if (!ok || name.trimmed().isEmpty()) {
            return;
        }
        qint64 siteId = -1;
        if (store->rowCount(QStringLiteral("CFGSITE")) > 0) {
            siteId = readIntCell(store, QStringLiteral("CFGSITE"), 0, "SITEID", -1);
        }
        qint64 newId = 0;
        QString err;
        if (!createDefaultAgvcObject(store, name.trimmed(), siteId, &newId, &err)) {
            QMessageBox::warning(this, trAgvc("新建失败"), err);
            return;
        }
        m_context->requestOpen(QStringLiteral("agvc.object:") + QString::number(newId));
    }

    void confirmDeleteObject(qint64 objectId) {
        StudioStore *store = m_context->store();
        const QString caption = objectCaption(store, QString::number(objectId));
        if (QMessageBox::question(this, trAgvc("删除调节对象"),
                                  trAgvc("确定删除调节对象「%1」及其全部参数和可控机组吗？")
                                      .arg(caption))
            != QMessageBox::Yes) {
            return;
        }
        const QString pageKey = QStringLiteral("agvc.object:") + QString::number(objectId);
        if (!m_context->closePages(QStringList() << pageKey)) {
            return;
        }
        QString err;
        if (!deleteAgvcObject(store, objectId, &err)) {
            QMessageBox::warning(this, trAgvc("删除失败"), err);
        }
    }

    StudioContext *m_context;
};

class AgvcObjectsPage : public RecordPage {
public:
    AgvcObjectsPage(const QString &key, StudioContext *context, QWidget *parent)
        : RecordPage(key, trAgvc("AGVC 调节对象列表"), moduleName(), context, parent) {
        RecordGridSpec grid;
        grid.table = QStringLiteral("AGVCADJUSTOBJ");
        grid.title = trAgvc("调节对象");
        grid.columns = QStringList()
                       << QStringLiteral("AGVCADJUSTOBJID")
                       << QStringLiteral("AGVCADJUSTOBJNAME")
                       << QStringLiteral("AGVCADJUSTOBJTYPE")
                       << QStringLiteral("AGVCSITEID")
                       << QStringLiteral("AGCISON")
                       << QStringLiteral("AVCISON")
                       << QStringLiteral("AGVCISDEBUG");
        grid.defaults.insert(QStringLiteral("AGVCADJUSTOBJTYPE"), QStringLiteral("1"));
        grid.defaults.insert(QStringLiteral("AGCISON"), QStringLiteral("0"));
        grid.defaults.insert(QStringLiteral("AVCISON"), QStringLiteral("0"));
        grid.defaults.insert(QStringLiteral("AGVCISDEBUG"), QStringLiteral("0"));
        if (context->store()->rowCount(QStringLiteral("CFGSITE")) > 0) {
            grid.defaults.insert(
                QStringLiteral("AGVCSITEID"),
                context->store()->cell(QStringLiteral("CFGSITE"), 0, QStringLiteral("SITEID")));
        } else {
            grid.defaults.insert(QStringLiteral("AGVCSITEID"), QStringLiteral("-1"));
        }
        grid.choices.insert(QStringLiteral("AGVCADJUSTOBJTYPE"), adjustObjTypeChoices);
        grid.choices.insert(QStringLiteral("AGCISON"),
                            []() { return yesNoChoices(trAgvc("退出"), trAgvc("投入")); });
        grid.choices.insert(QStringLiteral("AVCISON"),
                            []() { return yesNoChoices(trAgvc("退出"), trAgvc("投入")); });
        grid.choices.insert(QStringLiteral("AGVCISDEBUG"),
                            []() { return yesNoChoices(trAgvc("关闭"), trAgvc("开启")); });
        StudioStore *store = context->store();
        grid.choices.insert(QStringLiteral("AGVCSITEID"), [store]() {
            return studio::choicesOf(makeSiteChoice("AGVCSITEID", trAgvc("所属厂站")), store);
        });
        addGrid(grid);
    }

    void runCheck(StudioContext *ctx) override {
        if (ctx == nullptr || ctx->store() == nullptr) {
            return;
        }
        QStringList problems;
        collectProblems(&problems);
        for (int i = 0; i < problems.size(); ++i) {
            ctx->report(MessageLevel::Error, moduleName(),
                        problems.at(i).section(QLatin1Char('\t'), 1), pageKey(),
                        problems.at(i).section(QLatin1Char('\t'), 0, 0));
        }
        StudioStore snapshot;
        ctx->store()->buildCheckSnapshot(checkBuffers(), &snapshot);
        const QVector<studio::ValidationIssue> agvcIssues = validateAgvcConfig(&snapshot);
        for (int i = 0; i < agvcIssues.size(); ++i) {
            const studio::ValidationIssue &it = agvcIssues.at(i);
            ctx->report(it.level, it.module.isEmpty() ? moduleName() : it.module, it.text,
                        it.pageKey.isEmpty() ? pageKey() : it.pageKey, it.objectKey);
        }
        if (problems.isEmpty() && agvcIssues.isEmpty()) {
            ctx->report(MessageLevel::Info, moduleName(),
                        trAgvc("AGVC 控制配置校验通过，未发现问题"), pageKey());
        }
    }

protected:
    bool afterBuffersSaved(QString *error) override {
        StudioStore *store = context()->store();
        const QString objTable = QStringLiteral("AGVCADJUSTOBJ");
        QSet<qint64> liveIds;
        for (int r = 0; r < store->rowCount(objTable); ++r) {
            const qint64 id = readIntCell(store, objTable, r, "AGVCADJUSTOBJID", 0);
            if (id > 0) {
                liveIds.insert(id);
                if (!ensureCompanionRowsInBatch(store, id, error)) {
                    return false;
                }
            }
        }
        const char *const kChildTables[] = {"CFGAGVCUNIT", "CFGAGVCVIRTUAL", "CFGAGVCPARAM"};
        for (int t = 0; t < 3; ++t) {
            const QString child = QString::fromLatin1(kChildTables[t]);
            for (int r = store->rowCount(child) - 1; r >= 0; --r) {
                const qint64 ownerId = readIntCell(store, child, r, "AGVCADJUSTOBJID", 0);
                if (!liveIds.contains(ownerId)) {
                    if (!store->removeRow(child, r, error)) {
                        return false;
                    }
                }
            }
        }
        return true;
    }
};

class AgvcObjectPage : public RecordPage {
public:
    AgvcObjectPage(const QString &key, qint64 objectId, StudioContext *context, QWidget *parent)
        : RecordPage(key,
                     trAgvc("AGVC 对象 %1")
                         .arg(objectCaption(context->store(), QString::number(objectId))),
                     moduleName(), context, parent),
          m_objectId(objectId),
          m_pkgBar(new arp::ui::ToolBar(trAgvc("策略包"), QStringLiteral("toolbar.agvcPkg"), this)),
          m_importAction(nullptr),
          m_exportAction(nullptr) {
        const QString idStr = QString::number(objectId);
        StudioStore *store = context->store();

        studio::RecordFormSpec objForm;
        objForm.table = QStringLiteral("AGVCADJUSTOBJ");
        objForm.key = idStr;
        objForm.title = trAgvc("对象信息");
        objForm.params = objectFormSpecs();
        addForm(objForm);

        studio::RecordFormSpec paramForm;
        paramForm.table = QStringLiteral("CFGAGVCPARAM");
        paramForm.key = idStr;
        paramForm.title = trAgvc("控制参数");
        paramForm.params = paramFormSpecs();
        addForm(paramForm);

        studio::RecordFormSpec virtualForm;
        virtualForm.table = QStringLiteral("CFGAGVCVIRTUAL");
        virtualForm.key = idStr;
        virtualForm.title = trAgvc("虚装置映射");
        virtualForm.params = virtualFormSpecs();
        addForm(virtualForm);

        RecordGridSpec units;
        units.table = QStringLiteral("CFGAGVCUNIT");
        units.title = trAgvc("可控机组");
        units.filterColumn = QStringLiteral("AGVCADJUSTOBJID");
        units.filterValue = idStr;
        units.defaults.insert(QStringLiteral("SEQNO"), QStringLiteral("0"));
        units.defaults.insert(QStringLiteral("UNITKIND"), QStringLiteral("1"));
        units.defaults.insert(QStringLiteral("PRIORITY"), QStringLiteral("100"));
        units.defaults.insert(QStringLiteral("ENABLED"), QStringLiteral("1"));
        units.defaults.insert(QStringLiteral("FASTETHERNETPCS"), QStringLiteral("0"));
        units.defaults.insert(QStringLiteral("PSETTARGETKIND"), QStringLiteral("1"));
        units.defaults.insert(QStringLiteral("PSETCONTROLTYPE"), QStringLiteral("-1"));
        units.defaults.insert(QStringLiteral("QSETTARGETKIND"), QStringLiteral("1"));
        units.defaults.insert(QStringLiteral("QSETCONTROLTYPE"), QStringLiteral("-1"));
        units.defaults.insert(QStringLiteral("PRATED"), QStringLiteral("10"));
        units.defaults.insert(QStringLiteral("PMIN"), QStringLiteral("0"));
        units.defaults.insert(QStringLiteral("PMAX"), QStringLiteral("10"));
        units.defaults.insert(QStringLiteral("QMIN"), QStringLiteral("-5"));
        units.defaults.insert(QStringLiteral("QMAX"), QStringLiteral("5"));
        units.defaults.insert(QStringLiteral("SRATED"), QStringLiteral("11"));
        units.defaults.insert(QStringLiteral("PDEADBAND"), QStringLiteral("0.05"));
        units.defaults.insert(QStringLiteral("QDEADBAND"), QStringLiteral("0.05"));
        const int objRow = store->findRow(QStringLiteral("AGVCADJUSTOBJ"),
                                          QStringLiteral("AGVCADJUSTOBJID"), idStr);
        if (objRow >= 0) {
            const QString siteId =
                store->cell(QStringLiteral("AGVCADJUSTOBJ"), objRow, QStringLiteral("AGVCSITEID"));
            if (!siteId.isEmpty() && siteId != QLatin1String("-1")) {
                units.defaults.insert(QStringLiteral("SITEID"), siteId);
            }
        }
        units.choices.insert(QStringLiteral("UNITKIND"), unitKindChoices);
        units.choices.insert(QStringLiteral("ENABLED"),
                             []() { return yesNoChoices(trAgvc("退出"), trAgvc("参与")); });
        units.choices.insert(QStringLiteral("FASTETHERNETPCS"),
                             []() { return yesNoChoices(trAgvc("否"), trAgvc("是")); });
        units.choices.insert(QStringLiteral("PSETTARGETKIND"), targetKindChoices);
        units.choices.insert(QStringLiteral("QSETTARGETKIND"), targetKindChoices);
        units.choices.insert(QStringLiteral("PSETCONTROLTYPE"), controlTypeChoices);
        units.choices.insert(QStringLiteral("QSETCONTROLTYPE"), controlTypeChoices);
        units.choices.insert(QStringLiteral("SITEID"), [store]() {
            return studio::choicesOf(makeSiteChoice("SITEID", trAgvc("所属厂站")), store);
        });
        units.choices.insert(QStringLiteral("BAYID"), [store]() {
            return studio::choicesOf(makePointChoice("BAYID", trAgvc("所属间隔"), ParamSource::Bay),
                                     store);
        });
        units.choices.insert(QStringLiteral("EQUIPID"), [store]() {
            return studio::choicesOf(
                makePointChoice("EQUIPID", trAgvc("所属设备"), ParamSource::Equip), store);
        });
        units.choices.insert(QStringLiteral("PMEASYCID"), [store]() {
            return studio::choicesOf(
                makePointChoice("PMEASYCID", trAgvc("实测有功遥测"), ParamSource::Analog), store);
        });
        units.choices.insert(QStringLiteral("QMEASYCID"), [store]() {
            return studio::choicesOf(
                makePointChoice("QMEASYCID", trAgvc("实测无功遥测"), ParamSource::Analog), store);
        });
        units.choices.insert(QStringLiteral("ONLINEYXID"), [store]() {
            return studio::choicesOf(
                makePointChoice("ONLINEYXID", trAgvc("并网运行遥信"), ParamSource::Digital), store);
        });
        units.choices.insert(QStringLiteral("COMMFAULTYXID"), [store]() {
            return studio::choicesOf(
                makePointChoice("COMMFAULTYXID", trAgvc("通信故障遥信"), ParamSource::Digital),
                store);
        });
        units.choices.insert(QStringLiteral("LOCALLOCKYXID"), [store]() {
            return studio::choicesOf(
                makePointChoice("LOCALLOCKYXID", trAgvc("装置就地闭锁遥信"), ParamSource::Digital),
                store);
        });
        addGrid(units);

        m_importAction = m_pkgBar->addCommand(trAgvc("导入策略包"), arp::ui::IconKind::Import);
        m_exportAction = m_pkgBar->addCommand(trAgvc("导出策略包"), arp::ui::IconKind::Export);
        m_pkgBar->hide();
        connect(m_importAction, &QAction::triggered, this, [this]() { importPackageDialog(); });
        connect(m_exportAction, &QAction::triggered, this, [this]() { exportPackageDialog(); });
        updatePackageActions();
    }

    QList<QToolBar *> pageToolBars() override {
        QList<QToolBar *> bars = RecordPage::pageToolBars();
        bars.append(m_pkgBar);
        return bars;
    }

    void setEditable(bool editable) override {
        RecordPage::setEditable(editable);
        updatePackageActions();
    }

    void runCheck(StudioContext *ctx) override {
        if (ctx == nullptr || ctx->store() == nullptr) {
            return;
        }
        QStringList problems;
        collectProblems(&problems);
        for (int i = 0; i < problems.size(); ++i) {
            ctx->report(MessageLevel::Error, moduleName(),
                        problems.at(i).section(QLatin1Char('\t'), 1), pageKey(),
                        problems.at(i).section(QLatin1Char('\t'), 0, 0));
        }
        StudioStore snapshot;
        ctx->store()->buildCheckSnapshot(checkBuffers(), &snapshot);
        const QVector<studio::ValidationIssue> allIssues = validateAgvcConfig(&snapshot);
        QVector<studio::ValidationIssue> agvcIssues;
        for (int i = 0; i < allIssues.size(); ++i) {
            if (allIssues.at(i).pageKey == pageKey()) {
                agvcIssues.append(allIssues.at(i));
            }
        }
        for (int i = 0; i < agvcIssues.size(); ++i) {
            const studio::ValidationIssue &it = agvcIssues.at(i);
            ctx->report(it.level, it.module.isEmpty() ? moduleName() : it.module, it.text,
                        it.pageKey.isEmpty() ? pageKey() : it.pageKey, it.objectKey);
        }
        if (problems.isEmpty() && agvcIssues.isEmpty()) {
            ctx->report(MessageLevel::Info, moduleName(),
                        trAgvc("当前 AGVC 调节对象校验通过，未发现问题"), pageKey());
        }
    }

protected:
    void afterSave() override {
        setPageTitle(trAgvc("AGVC 对象 %1")
                         .arg(objectCaption(context()->store(), QString::number(m_objectId))));
    }

private:
    void updatePackageActions() {
        if (m_importAction != nullptr) {
            m_importAction->setEnabled(isEditable() && !recordDeleted());
        }
        if (m_exportAction != nullptr) {
            m_exportAction->setEnabled(!recordDeleted());
        }
    }

    void importPackageDialog() {
        if (isModified()) {
            QMessageBox::information(this, trAgvc("导入策略包"),
                                     trAgvc("请先保存或撤销当前页未保存的修改，再导入策略包。"));
            return;
        }
        const QString path = QFileDialog::getOpenFileName(
            this, trAgvc("导入 AGVC 加密策略包"), QString(),
            trAgvc("AGVC 策略包 (*.arpctl);;全部文件 (*)"));
        if (path.isEmpty()) {
            return;
        }
        ObjectPackage pkg;
        QString err;
        if (!PackageCodec::loadPackageFile(path, &pkg, &err)) {
            QMessageBox::warning(this, trAgvc("导入策略包失败"), err);
            return;
        }
        pkg.objectId = m_objectId;
        const ValidationCatalog catalog = buildCatalogFromStore(context()->store());
        QVector<ValidationIssue> issues;
        if (!PackageValidator::validate(pkg, catalog, &issues)) {
            QStringList errs;
            for (int i = 0; i < issues.size(); ++i) {
                if (issues.at(i).isError) {
                    errs.append(QStringLiteral("%1: %2").arg(issues.at(i).field,
                                                             issues.at(i).message));
                }
            }
            QMessageBox::warning(this, trAgvc("策略包校验未通过"), errs.join(QLatin1Char('\n')));
            return;
        }
        if (!applyObjectPackageToStore(context()->store(), pkg, &err)) {
            QMessageBox::warning(this, trAgvc("写入配置库失败"), err);
            return;
        }
        context()->report(MessageLevel::Info, moduleName(),
                          trAgvc("已导入策略包至调节对象 %1（机组 %2 台）")
                              .arg(m_objectId)
                              .arg(pkg.units.size()),
                          pageKey(), QString());
    }

    void exportPackageDialog() {
        if (isModified()) {
            QMessageBox::information(this, trAgvc("导出策略包"),
                                     trAgvc("请先保存当前页修改，再导出策略包。"));
            return;
        }
        ObjectPackage pkg;
        QString err;
        if (!buildObjectPackageFromStore(context()->store(), m_objectId, &pkg, &err)) {
            QMessageBox::warning(this, trAgvc("导出策略包失败"), err);
            return;
        }
        const ValidationCatalog catalog = buildCatalogFromStore(context()->store());
        QVector<ValidationIssue> issues;
        if (!PackageValidator::validate(pkg, catalog, &issues)) {
            QStringList errs;
            for (int i = 0; i < issues.size(); ++i) {
                if (issues.at(i).isError) {
                    errs.append(QStringLiteral("%1: %2").arg(issues.at(i).field,
                                                             issues.at(i).message));
                }
            }
            QMessageBox::warning(this, trAgvc("策略包校验未通过"), errs.join(QLatin1Char('\n')));
            return;
        }
        const QVector<studio::ValidationIssue> fullIssues = validateAgvcConfig(context()->store());
        QStringList crossErrs;
        for (int i = 0; i < fullIssues.size(); ++i) {
            if (fullIssues.at(i).level == MessageLevel::Error
                && fullIssues.at(i).pageKey == pageKey()) {
                crossErrs.append(fullIssues.at(i).text);
            }
        }
        if (!crossErrs.isEmpty()) {
            QMessageBox::warning(this, trAgvc("策略包校验未通过"),
                                 crossErrs.join(QLatin1Char('\n')));
            return;
        }
        const QString defaultName = QStringLiteral("agvc_obj_%1.arpctl").arg(m_objectId);
        const QString path = QFileDialog::getSaveFileName(
            this, trAgvc("导出 AGVC 加密策略包"), defaultName,
            trAgvc("AGVC 策略包 (*.arpctl);;全部文件 (*)"));
        if (path.isEmpty()) {
            return;
        }
        if (!exportObjectPackageFromStore(context()->store(), m_objectId, path, &err)) {
            QMessageBox::warning(this, trAgvc("导出策略包失败"), err);
            return;
        }
        context()->report(
            MessageLevel::Info, moduleName(),
            trAgvc("已导出策略包 %1（CRC32=0x%2）")
                .arg(path, QString::number(pkg.crc32, 16).rightJustified(8, QLatin1Char('0'))),
            pageKey(), QString());
    }

    qint64 m_objectId;
    arp::ui::ToolBar *m_pkgBar;
    QAction *m_importAction;
    QAction *m_exportAction;
};

ConfigPage *createObjectsPage(const QString &key, StudioContext *context, QWidget *parent) {
    return new AgvcObjectsPage(key, context, parent);
}

ConfigPage *createObjectPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString idStr = keyOf(key);
    bool ok = false;
    const qint64 objectId = idStr.toLongLong(&ok);
    if (!ok || objectId <= 0) {
        return nullptr;
    }
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("AGVCADJUSTOBJ"), QStringLiteral("AGVCADJUSTOBJID"), idStr)
        < 0) {
        return nullptr;
    }
    // 只读态严禁在打开页面时写库或改动配置缓存；仅可编辑态才补齐/迁移缺失关系表行。
    if (context->canEdit()
        && (store->findRow(QStringLiteral("CFGAGVCPARAM"), QStringLiteral("AGVCADJUSTOBJID"), idStr)
                < 0
            || store->findRow(QStringLiteral("CFGAGVCVIRTUAL"), QStringLiteral("AGVCADJUSTOBJID"),
                              idStr)
                   < 0)) {
        store->beginBatch();
        QString err;
        if (!ensureCompanionRowsInBatch(store, objectId, &err)) {
            store->failBatch(err);
        }
        if (!store->endBatch(&err) && !err.isEmpty()) {
            context->report(MessageLevel::Error, moduleName(), err, key,
                            QStringLiteral("AGVCADJUSTOBJ:") + idStr);
        }
    }
    return new AgvcObjectPage(key, objectId, context, parent);
}

class AgvcSection : public NavigatorSection {
public:
    QString title() const override { return moduleName(); }

    QWidget *createWidget(StudioContext *context, QWidget *parent) override {
        return new AgvcNavigator(context, parent);
    }

    QString selectedPageKey(QWidget *widget) const override {
        NavigatorTree *nav = static_cast<NavigatorTree *>(widget);
        return nav == nullptr ? QString() : nav->selectedPageKey();
    }
};

}  // namespace

void registerStudio(StudioRegistry *registry) {
    if (registry == nullptr) {
        return;
    }
    registry->addSection(studio::SectionOrder::kAgvc, new AgvcSection);
    registry->addPageFactory(QStringLiteral("agvc.objects"), createObjectsPage);
    registry->addPageFactory(QStringLiteral("agvc.object"), createObjectPage);
    registry->addFullCheck(studio::SectionOrder::kAgvc, [](StudioContext *context) {
        if (context == nullptr || context->checkStore() == nullptr) {
            return;
        }
        studio::reportValidationIssues(context, moduleName(),
                                       validateAgvcConfig(context->checkStore()),
                                       trAgvc("AGVC 控制配置校验通过，未发现问题"));
    });
}

QVector<studio::ValidationIssue> validateAgvcConfig(const StudioStore *store) {
    QVector<studio::ValidationIssue> issues;
    if (store == nullptr) {
        return issues;
    }
    const ValidationCatalog catalog = buildCatalogFromStore(store);
    const QString objTable = QStringLiteral("AGVCADJUSTOBJ");

    QSet<qint64> liveObjectIds;
    QVector<qint64> orderedObjectIds;
    for (int r = 0; r < store->rowCount(objTable); ++r) {
        const qint64 objectId = readIntCell(store, objTable, r, "AGVCADJUSTOBJID", 0);
        if (objectId <= 0) {
            studio::ValidationIssue iss;
            iss.level = MessageLevel::Error;
            iss.ruleId = QStringLiteral("AGVC.CFG");
            iss.module = moduleName();
            iss.text = trAgvc("AGVCADJUSTOBJ 第 %1 行的调节对象编号必须大于 0").arg(r + 1);
            iss.pageKey = QStringLiteral("agvc.objects");
            iss.objectKey = QStringLiteral("AGVCADJUSTOBJ:") + store->primaryKeyOf(objTable, r);
            issues.append(iss);
            continue;
        }
        if (liveObjectIds.contains(objectId)) {
            studio::ValidationIssue iss;
            iss.level = MessageLevel::Error;
            iss.ruleId = QStringLiteral("AGVC.CFG");
            iss.module = moduleName();
            iss.text = trAgvc("调节对象编号 %1 在 AGVCADJUSTOBJ 中重复").arg(objectId);
            iss.pageKey = QStringLiteral("agvc.objects");
            iss.objectKey = QStringLiteral("AGVCADJUSTOBJ:") + QString::number(objectId);
            issues.append(iss);
            continue;
        }
        liveObjectIds.insert(objectId);
        orderedObjectIds.append(objectId);
    }

    // 1. 单对象校验 + 跨对象同一控制目标/虚点输出双写冲突检查。
    QHash<QPair<qint64, qint64>, qint64> controlTargetOwners;
    QHash<qint64, qint64> virtualYcOwners;
    QHash<qint64, qint64> virtualYxOwners;

    auto claimControlTarget = [&](qint64 objectId, const QString &objName, qint64 kind, qint64 id,
                                  const QString &objectKey, const QString &desc) {
        if (id <= 0) {
            return;
        }
        const QPair<qint64, qint64> key(kind, id);
        if (controlTargetOwners.contains(key) && controlTargetOwners.value(key) != objectId) {
            studio::ValidationIssue iss;
            iss.level = MessageLevel::Error;
            iss.ruleId = QStringLiteral("AGVC.CONFLICT");
            iss.module = moduleName();
            iss.text = trAgvc("调节对象 %1（%2）%3 (%4, %5) 与调节对象 %6 跨对象冲突")
                           .arg(objectId)
                           .arg(objName, desc)
                           .arg(kind)
                           .arg(id)
                           .arg(controlTargetOwners.value(key));
            iss.pageKey = QStringLiteral("agvc.object:") + QString::number(objectId);
            iss.objectKey = objectKey;
            issues.append(iss);
        } else {
            controlTargetOwners.insert(key, objectId);
        }
    };
    auto claimVirtualYc = [&](qint64 objectId, const QString &objName, qint64 ycId,
                              const char *colName) {
        if (ycId <= 0) {
            return;
        }
        if (virtualYcOwners.contains(ycId) && virtualYcOwners.value(ycId) != objectId) {
            studio::ValidationIssue iss;
            iss.level = MessageLevel::Error;
            iss.ruleId = QStringLiteral("AGVC.CONFLICT");
            iss.module = moduleName();
            iss.text = trAgvc("调节对象 %1（%2）虚装置返送遥测 %3 与调节对象 %4 跨对象双写冲突")
                           .arg(objectId)
                           .arg(objName)
                           .arg(ycId)
                           .arg(virtualYcOwners.value(ycId));
            iss.pageKey = QStringLiteral("agvc.object:") + QString::number(objectId);
            iss.objectKey = QStringLiteral("CFGAGVCVIRTUAL#") + QString::fromLatin1(colName);
            issues.append(iss);
        } else {
            virtualYcOwners.insert(ycId, objectId);
        }
    };
    auto claimVirtualYx = [&](qint64 objectId, const QString &objName, qint64 yxId,
                              const char *colName) {
        if (yxId <= 0) {
            return;
        }
        if (virtualYxOwners.contains(yxId) && virtualYxOwners.value(yxId) != objectId) {
            studio::ValidationIssue iss;
            iss.level = MessageLevel::Error;
            iss.ruleId = QStringLiteral("AGVC.CONFLICT");
            iss.module = moduleName();
            iss.text = trAgvc("调节对象 %1（%2）虚装置返送遥信 %3 与调节对象 %4 跨对象双写冲突")
                           .arg(objectId)
                           .arg(objName)
                           .arg(yxId)
                           .arg(virtualYxOwners.value(yxId));
            iss.pageKey = QStringLiteral("agvc.object:") + QString::number(objectId);
            iss.objectKey = QStringLiteral("CFGAGVCVIRTUAL#") + QString::fromLatin1(colName);
            issues.append(iss);
        } else {
            virtualYxOwners.insert(yxId, objectId);
        }
    };

    for (int idx = 0; idx < orderedObjectIds.size(); ++idx) {
        const qint64 objectId = orderedObjectIds.at(idx);
        const QVector<studio::ValidationIssue> one = validateSingleObject(store, objectId, catalog);
        for (int i = 0; i < one.size(); ++i) {
            issues.append(one.at(i));
        }

        ObjectPackage pkg;
        QString buildErr;
        if (!buildObjectPackageFromStore(store, objectId, &pkg, &buildErr)) {
            continue;
        }
        const VirtualPointMap &vp = pkg.virtualPoints;
        claimControlTarget(objectId, pkg.objectName, vp.agcTargetKind, vp.agcTargetCmdId,
                           QStringLiteral("CFGAGVCVIRTUAL#AGCTARGETCMDID"),
                           trAgvc("虚点AGC目标命令"));
        claimControlTarget(objectId, pkg.objectName, vp.avcTargetKind, vp.avcTargetCmdId,
                           QStringLiteral("CFGAGVCVIRTUAL#AVCTARGETCMDID"),
                           trAgvc("虚点AVC目标命令"));
        claimControlTarget(objectId, pkg.objectName, rtdb::SetpointTargetControl, vp.agcEnableCmdId,
                           QStringLiteral("CFGAGVCVIRTUAL#AGCENABLECMDID"),
                           trAgvc("虚点AGC投退命令"));
        claimControlTarget(objectId, pkg.objectName, rtdb::SetpointTargetControl, vp.avcEnableCmdId,
                           QStringLiteral("CFGAGVCVIRTUAL#AVCENABLECMDID"),
                           trAgvc("虚点AVC投退命令"));
        claimControlTarget(objectId, pkg.objectName, rtdb::SetpointTargetControl, vp.debugModeCmdId,
                           QStringLiteral("CFGAGVCVIRTUAL#DEBUGMODECMDID"),
                           trAgvc("虚点调试切换命令"));
        claimControlTarget(objectId, pkg.objectName, rtdb::SetpointTargetControl,
                           vp.remoteModeCmdId, QStringLiteral("CFGAGVCVIRTUAL#REMOTEMODECMDID"),
                           trAgvc("虚点远方就地命令"));

        for (int uIdx = 0; uIdx < pkg.units.size(); ++uIdx) {
            const UnitConfig &u = pkg.units.at(uIdx);
            claimControlTarget(objectId, pkg.objectName, u.pSetTargetKind, u.pSetTargetId,
                               QStringLiteral("CFGAGVCUNIT:"), trAgvc("机组有功遥调目标"));
            claimControlTarget(objectId, pkg.objectName, u.qSetTargetKind, u.qSetTargetId,
                               QStringLiteral("CFGAGVCUNIT:"), trAgvc("机组无功遥调目标"));
        }

        claimVirtualYc(objectId, pkg.objectName, vp.activePTargetYcId, "ACTIVEPTARGETYCID");
        claimVirtualYc(objectId, pkg.objectName, vp.activeQTargetYcId, "ACTIVEQTARGETYCID");
        claimVirtualYc(objectId, pkg.objectName, vp.pCapMaxYcId, "PCAPMAXYCID");
        claimVirtualYc(objectId, pkg.objectName, vp.pCapMinYcId, "PCAPMINYCID");
        claimVirtualYc(objectId, pkg.objectName, vp.qCapMaxYcId, "QCAPMAXYCID");
        claimVirtualYc(objectId, pkg.objectName, vp.qCapMinYcId, "QCAPMINYCID");
        claimVirtualYc(objectId, pkg.objectName, vp.agcIntegralYcId, "AGCINTEGRALYCID");
        claimVirtualYc(objectId, pkg.objectName, vp.avcIntegralYcId, "AVCINTEGRALYCID");
        claimVirtualYc(objectId, pkg.objectName, vp.agcRampedYcId, "AGCRAMPEDYCID");
        claimVirtualYc(objectId, pkg.objectName, vp.lockMaskYcId, "LOCKMASKYCID");
        claimVirtualYc(objectId, pkg.objectName, vp.packageCrcYcId, "PACKAGECRCYCID");

        claimVirtualYx(objectId, pkg.objectName, vp.agcOnYxId, "AGCONYXID");
        claimVirtualYx(objectId, pkg.objectName, vp.avcOnYxId, "AVCONYXID");
        claimVirtualYx(objectId, pkg.objectName, vp.remoteYxId, "REMOTEYXID");
        claimVirtualYx(objectId, pkg.objectName, vp.debugYxId, "DEBUGYXID");
        claimVirtualYx(objectId, pkg.objectName, vp.lockedYxId, "LOCKEDYXID");
    }

    // 2. 孤立子表行检查（CFGAGVCPARAM / CFGAGVCVIRTUAL / CFGAGVCUNIT 引用了不存在的 AGVCADJUSTOBJID）。
    const char *const kChildTables[] = {"CFGAGVCPARAM", "CFGAGVCVIRTUAL", "CFGAGVCUNIT"};
    for (int t = 0; t < 3; ++t) {
        const QString childTable = QString::fromLatin1(kChildTables[t]);
        QSet<qint64> seenSingletons;
        for (int r = 0; r < store->rowCount(childTable); ++r) {
            const qint64 ownerId = readIntCell(store, childTable, r, "AGVCADJUSTOBJID", 0);
            const QString pk = store->primaryKeyOf(childTable, r);
            if (ownerId <= 0 || !liveObjectIds.contains(ownerId)) {
                studio::ValidationIssue iss;
                iss.level = MessageLevel::Error;
                iss.ruleId = QStringLiteral("AGVC.ORPHAN");
                iss.module = moduleName();
                iss.text = trAgvc("孤立子表记录 %1（行键=%2）引用了不存在的调节对象 AGVCADJUSTOBJID=%3")
                               .arg(childTable, pk)
                               .arg(ownerId);
                iss.pageKey = QStringLiteral("agvc.objects");
                iss.objectKey = childTable + QLatin1Char(':') + pk;
                issues.append(iss);
            } else if (t < 2) {
                if (seenSingletons.contains(ownerId)) {
                    studio::ValidationIssue iss;
                    iss.level = MessageLevel::Error;
                    iss.ruleId = QStringLiteral("AGVC.DUPLICATE");
                    iss.module = moduleName();
                    iss.text = trAgvc("%1 中存在重复的 AGVCADJUSTOBJID=%2 记录")
                                   .arg(childTable)
                                   .arg(ownerId);
                    iss.pageKey = QStringLiteral("agvc.object:") + QString::number(ownerId);
                    iss.objectKey = childTable + QLatin1Char(':') + pk;
                    issues.append(iss);
                } else {
                    seenSingletons.insert(ownerId);
                }
            }
        }
    }

    return issues;
}

bool buildObjectPackageFromStore(const StudioStore *store, qint64 objectId, ObjectPackage *out,
                                 QString *error) {
    if (store == nullptr || out == nullptr || objectId <= 0) {
        return setError(error, trAgvc("参数无效或配置缓存未就绪"));
    }
    const QString idStr = QString::number(objectId);
    const QString objTable = QStringLiteral("AGVCADJUSTOBJ");
    const int objRow = store->findRow(objTable, QStringLiteral("AGVCADJUSTOBJID"), idStr);
    if (objRow < 0) {
        return setError(error, trAgvc("未找到调节对象 AGVCADJUSTOBJID=%1").arg(objectId));
    }

    ObjectPackage pkg;
    const ObjectPackage def;
    pkg.objectId = objectId;
    const QString dbName =
        store->cell(objTable, objRow, QStringLiteral("AGVCADJUSTOBJNAME")).trimmed();
    pkg.objectName = dbName.isEmpty() ? QStringLiteral("AGVC_%1").arg(objectId) : dbName;
    pkg.objectType = readIntCell(store, objTable, objRow, "AGVCADJUSTOBJTYPE",
                                 static_cast<qint64>(AdjustObjRenewableAgvc));
    pkg.siteId = readIntCell(store, objTable, objRow, "AGVCSITEID", -1);
    pkg.agc.enabled = (readIntCell(store, objTable, objRow, "AGCISON", 0) != 0);
    pkg.avc.enabled = (readIntCell(store, objTable, objRow, "AVCISON", 0) != 0);
    pkg.debugMode = (readIntCell(store, objTable, objRow, "AGVCISDEBUG", 0) != 0);

    const QString pTable = QStringLiteral("CFGAGVCPARAM");
    const int pRow = store->findRow(pTable, QStringLiteral("AGVCADJUSTOBJID"), idStr);
    if (pRow < 0) {
        const qint64 fileCfgInfoId = readIntCell(store, objTable, objRow, "FILECFGINFOID", 0);
        if (fileCfgInfoId > 0 && store->dbBacked() && store->database() != nullptr
            && store->database()->isOpen()) {
            ObjectPackage legacyPkg;
            if (!Store::loadLegacyPackageByFileId(store->database(), objectId, fileCfgInfoId,
                                                  &legacyPkg, error)) {
                return false;
            }
            legacyPkg.objectId = objectId;
            if (!dbName.isEmpty()) {
                legacyPkg.objectName = dbName;
            }
            if (pkg.objectType > 0) {
                legacyPkg.objectType = pkg.objectType;
            }
            legacyPkg.siteId = pkg.siteId;
            legacyPkg.agc.enabled = pkg.agc.enabled;
            legacyPkg.avc.enabled = pkg.avc.enabled;
            legacyPkg.debugMode = pkg.debugMode;
            legacyPkg.crc32 = PackageCodec::computePackageCrc32(legacyPkg, &legacyPkg.sha256);
            *out = legacyPkg;
            return true;
        }
    }
    if (pRow >= 0) {
        pkg.siteName = store->cell(pTable, pRow, QStringLiteral("SITENAME"));
        pkg.remoteMode = (readIntCell(store, pTable, pRow, "REMOTEMODE", 1) != 0);
        pkg.gridPYcId = readIntCell(store, pTable, pRow, "GRIDPYCID", def.gridPYcId);
        pkg.gridQYcId = readIntCell(store, pTable, pRow, "GRIDQYCID", def.gridQYcId);
        pkg.gridVYcId = readIntCell(store, pTable, pRow, "GRIDVYCID", def.gridVYcId);
        pkg.gridFreqYcId = readIntCell(store, pTable, pRow, "GRIDFREQYCID", def.gridFreqYcId);
        pkg.gridBreakerYxId =
            readIntCell(store, pTable, pRow, "GRIDBREAKERYXID", def.gridBreakerYxId);
        pkg.emergencyStopYxId =
            readIntCell(store, pTable, pRow, "EMERGENCYSTOPYXID", def.emergencyStopYxId);
        pkg.bayWfLockYxId = readIntCell(store, pTable, pRow, "BAYWFLOCKYXID", def.bayWfLockYxId);
        pkg.dataBeatTimeoutMs =
            readIntCell(store, pTable, pRow, "DATABEATTIMEOUTMS", def.dataBeatTimeoutMs);
        pkg.sampleMaxAgeMs =
            readIntCell(store, pTable, pRow, "SAMPLEMAXAGEMS", def.sampleMaxAgeMs);
        pkg.setpointTtlMs = readIntCell(store, pTable, pRow, "SETPOINTTTLMS", def.setpointTtlMs);

        pkg.agc.targetSource = static_cast<AgcTargetSource>(
            readIntCell(store, pTable, pRow, "AGCTARGETSOURCE",
                        static_cast<qint64>(def.agc.targetSource)));
        pkg.agc.allocPolicy = static_cast<AgcAllocPolicy>(
            readIntCell(store, pTable, pRow, "AGCALLOCPOLICY",
                        static_cast<qint64>(def.agc.allocPolicy)));
        pkg.agc.scheduleTargetMw =
            readDoubleCell(store, pTable, pRow, "AGCSCHEDULETARGETMW", def.agc.scheduleTargetMw);
        pkg.agc.pMinStationMw =
            readDoubleCell(store, pTable, pRow, "AGCPMINSTATIONMW", def.agc.pMinStationMw);
        pkg.agc.pMaxStationMw =
            readDoubleCell(store, pTable, pRow, "AGCPMAXSTATIONMW", def.agc.pMaxStationMw);
        pkg.agc.deadbandMw =
            readDoubleCell(store, pTable, pRow, "AGCDEADBANDMW", def.agc.deadbandMw);
        pkg.agc.rampMwPerMin =
            readDoubleCell(store, pTable, pRow, "AGCRAMPMWPERMIN", def.agc.rampMwPerMin);
        pkg.agc.kp = readDoubleCell(store, pTable, pRow, "AGCKP", def.agc.kp);
        pkg.agc.ki = readDoubleCell(store, pTable, pRow, "AGCKI", def.agc.ki);
        pkg.agc.integralLimitMw =
            readDoubleCell(store, pTable, pRow, "AGCINTEGRALLIMITMW", def.agc.integralLimitMw);
        pkg.agc.periodMs =
            static_cast<int>(readIntCell(store, pTable, pRow, "AGCPERIODMS", def.agc.periodMs));

        pkg.avc.mode = static_cast<AvcMode>(
            readIntCell(store, pTable, pRow, "AVCMODE", static_cast<qint64>(def.avc.mode)));
        pkg.avc.pqPolicy = static_cast<PqConflictPolicy>(
            readIntCell(store, pTable, pRow, "AVCPQPOLICY", static_cast<qint64>(def.avc.pqPolicy)));
        pkg.avc.targetVoltageKv =
            readDoubleCell(store, pTable, pRow, "AVCTARGETVOLTAGEKV", def.avc.targetVoltageKv);
        pkg.avc.targetReactiveMvar = readDoubleCell(store, pTable, pRow, "AVCTARGETREACTIVEMVAR",
                                                    def.avc.targetReactiveMvar);
        pkg.avc.targetPowerFactor = readDoubleCell(store, pTable, pRow, "AVCTARGETPOWERFACTOR",
                                                   def.avc.targetPowerFactor);
        pkg.avc.vMinKv = readDoubleCell(store, pTable, pRow, "AVCVMINKV", def.avc.vMinKv);
        pkg.avc.vMaxKv = readDoubleCell(store, pTable, pRow, "AVCVMAXKV", def.avc.vMaxKv);
        pkg.avc.vEmergLowKv =
            readDoubleCell(store, pTable, pRow, "AVCVEMERGLOWKV", def.avc.vEmergLowKv);
        pkg.avc.vEmergHighKv =
            readDoubleCell(store, pTable, pRow, "AVCVEMERGHIGHKV", def.avc.vEmergHighKv);
        pkg.avc.qMinStationMvar =
            readDoubleCell(store, pTable, pRow, "AVCQMINSTATIONMVAR", def.avc.qMinStationMvar);
        pkg.avc.qMaxStationMvar =
            readDoubleCell(store, pTable, pRow, "AVCQMAXSTATIONMVAR", def.avc.qMaxStationMvar);
        pkg.avc.vDeadbandKv =
            readDoubleCell(store, pTable, pRow, "AVCVDEADBANDKV", def.avc.vDeadbandKv);
        pkg.avc.qDeadbandMvar =
            readDoubleCell(store, pTable, pRow, "AVCQDEADBANDMVAR", def.avc.qDeadbandMvar);
        pkg.avc.pfDeadband =
            readDoubleCell(store, pTable, pRow, "AVCPFDEADBAND", def.avc.pfDeadband);
        pkg.avc.vGainMvarPerKv =
            readDoubleCell(store, pTable, pRow, "AVCVGAINMVARPERKV", def.avc.vGainMvarPerKv);
        pkg.avc.kp = readDoubleCell(store, pTable, pRow, "AVCKP", def.avc.kp);
        pkg.avc.ki = readDoubleCell(store, pTable, pRow, "AVCKI", def.avc.ki);
        pkg.avc.integralLimitMvar =
            readDoubleCell(store, pTable, pRow, "AVCINTEGRALLIMITMVAR", def.avc.integralLimitMvar);
        pkg.avc.svgReserveRatio =
            readDoubleCell(store, pTable, pRow, "AVCSVGRESERVERATIO", def.avc.svgReserveRatio);
        pkg.avc.svgTransferStepMvar = readDoubleCell(store, pTable, pRow, "AVCSVGTRANSFERSTEPMVAR",
                                                     def.avc.svgTransferStepMvar);
        pkg.avc.periodMs =
            static_cast<int>(readIntCell(store, pTable, pRow, "AVCPERIODMS", def.avc.periodMs));

        pkg.pfr.mode = static_cast<PfrMode>(
            readIntCell(store, pTable, pRow, "PFRMODE", static_cast<qint64>(def.pfr.mode)));
        pkg.pfr.nominalFreqHz =
            readDoubleCell(store, pTable, pRow, "PFRNOMINALFREQHZ", def.pfr.nominalFreqHz);
        pkg.pfr.deadbandHz =
            readDoubleCell(store, pTable, pRow, "PFRDEADBANDHZ", def.pfr.deadbandHz);
        pkg.pfr.droopRatio =
            readDoubleCell(store, pTable, pRow, "PFRDROOPRATIO", def.pfr.droopRatio);
        pkg.pfr.maxDeltaPMw =
            readDoubleCell(store, pTable, pRow, "PFRMAXDELTAPMW", def.pfr.maxDeltaPMw);
        pkg.pfr.externalActiveYxId =
            readIntCell(store, pTable, pRow, "PFREXTERNALACTIVEYXID", def.pfr.externalActiveYxId);
        pkg.pfr.softwarePeriodMs = static_cast<int>(
            readIntCell(store, pTable, pRow, "PFRSOFTWAREPERIODMS", def.pfr.softwarePeriodMs));
    }

    const QString vTable = QStringLiteral("CFGAGVCVIRTUAL");
    const int vRow = store->findRow(vTable, QStringLiteral("AGVCADJUSTOBJID"), idStr);
    if (vRow >= 0) {
        VirtualPointMap &vp = pkg.virtualPoints;
        const VirtualPointMap vDef;
        vp.virtualUnitId = readIntCell(store, vTable, vRow, "VIRTUALUNITID", vDef.virtualUnitId);
        vp.agcTargetKind = readIntCell(store, vTable, vRow, "AGCTARGETKIND", vDef.agcTargetKind);
        vp.agcTargetCmdId = readIntCell(store, vTable, vRow, "AGCTARGETCMDID", vDef.agcTargetCmdId);
        vp.avcTargetKind = readIntCell(store, vTable, vRow, "AVCTARGETKIND", vDef.avcTargetKind);
        vp.avcTargetCmdId = readIntCell(store, vTable, vRow, "AVCTARGETCMDID", vDef.avcTargetCmdId);
        vp.agcEnableCmdId = readIntCell(store, vTable, vRow, "AGCENABLECMDID", vDef.agcEnableCmdId);
        vp.avcEnableCmdId = readIntCell(store, vTable, vRow, "AVCENABLECMDID", vDef.avcEnableCmdId);
        vp.debugModeCmdId = readIntCell(store, vTable, vRow, "DEBUGMODECMDID", vDef.debugModeCmdId);
        vp.remoteModeCmdId =
            readIntCell(store, vTable, vRow, "REMOTEMODECMDID", vDef.remoteModeCmdId);
        vp.activePTargetYcId =
            readIntCell(store, vTable, vRow, "ACTIVEPTARGETYCID", vDef.activePTargetYcId);
        vp.activeQTargetYcId =
            readIntCell(store, vTable, vRow, "ACTIVEQTARGETYCID", vDef.activeQTargetYcId);
        vp.pCapMaxYcId = readIntCell(store, vTable, vRow, "PCAPMAXYCID", vDef.pCapMaxYcId);
        vp.pCapMinYcId = readIntCell(store, vTable, vRow, "PCAPMINYCID", vDef.pCapMinYcId);
        vp.qCapMaxYcId = readIntCell(store, vTable, vRow, "QCAPMAXYCID", vDef.qCapMaxYcId);
        vp.qCapMinYcId = readIntCell(store, vTable, vRow, "QCAPMINYCID", vDef.qCapMinYcId);
        vp.agcIntegralYcId =
            readIntCell(store, vTable, vRow, "AGCINTEGRALYCID", vDef.agcIntegralYcId);
        vp.avcIntegralYcId =
            readIntCell(store, vTable, vRow, "AVCINTEGRALYCID", vDef.avcIntegralYcId);
        vp.agcRampedYcId = readIntCell(store, vTable, vRow, "AGCRAMPEDYCID", vDef.agcRampedYcId);
        vp.lockMaskYcId = readIntCell(store, vTable, vRow, "LOCKMASKYCID", vDef.lockMaskYcId);
        vp.packageCrcYcId = readIntCell(store, vTable, vRow, "PACKAGECRCYCID", vDef.packageCrcYcId);
        vp.agcOnYxId = readIntCell(store, vTable, vRow, "AGCONYXID", vDef.agcOnYxId);
        vp.avcOnYxId = readIntCell(store, vTable, vRow, "AVCONYXID", vDef.avcOnYxId);
        vp.remoteYxId = readIntCell(store, vTable, vRow, "REMOTEYXID", vDef.remoteYxId);
        vp.debugYxId = readIntCell(store, vTable, vRow, "DEBUGYXID", vDef.debugYxId);
        vp.lockedYxId = readIntCell(store, vTable, vRow, "LOCKEDYXID", vDef.lockedYxId);
    }

    struct UnitRowEntry {
        qint64 seqNo;
        qint64 rowId;
        UnitConfig cfg;
    };
    QVector<UnitRowEntry> unitEntries;
    const QString uTable = QStringLiteral("CFGAGVCUNIT");
    const UnitConfig uDef;
    for (int r = 0; r < store->rowCount(uTable); ++r) {
        if (readIntCell(store, uTable, r, "AGVCADJUSTOBJID", -1) != objectId) {
            continue;
        }
        UnitRowEntry entry;
        entry.seqNo = readIntCell(store, uTable, r, "SEQNO", 0);
        entry.rowId = readIntCell(store, uTable, r, "ID", 0);
        UnitConfig &u = entry.cfg;
        u.unitId = readIntCell(store, uTable, r, "UNITID", uDef.unitId);
        u.equipId = readIntCell(store, uTable, r, "EQUIPID", uDef.equipId);
        u.bayId = readIntCell(store, uTable, r, "BAYID", uDef.bayId);
        u.siteId = readIntCell(store, uTable, r, "SITEID", uDef.siteId);
        u.name = store->cell(uTable, r, QStringLiteral("UNITNAME"));
        u.kind = static_cast<UnitKind>(
            readIntCell(store, uTable, r, "UNITKIND", static_cast<qint64>(uDef.kind)));
        u.priority = static_cast<int>(readIntCell(store, uTable, r, "PRIORITY", uDef.priority));
        u.enabled = (readIntCell(store, uTable, r, "ENABLED", uDef.enabled ? 1 : 0) != 0);
        u.fastEthernetPcs =
            (readIntCell(store, uTable, r, "FASTETHERNETPCS", uDef.fastEthernetPcs ? 1 : 0) != 0);
        u.pMeasYcId = readIntCell(store, uTable, r, "PMEASYCID", uDef.pMeasYcId);
        u.qMeasYcId = readIntCell(store, uTable, r, "QMEASYCID", uDef.qMeasYcId);
        u.onlineYxId = readIntCell(store, uTable, r, "ONLINEYXID", uDef.onlineYxId);
        u.commFaultYxId = readIntCell(store, uTable, r, "COMMFAULTYXID", uDef.commFaultYxId);
        u.localLockYxId = readIntCell(store, uTable, r, "LOCALLOCKYXID", uDef.localLockYxId);
        u.pSetTargetKind = readIntCell(store, uTable, r, "PSETTARGETKIND", uDef.pSetTargetKind);
        u.pSetTargetId = readIntCell(store, uTable, r, "PSETTARGETID", uDef.pSetTargetId);
        u.pSetControlType = static_cast<qint32>(
            readIntCell(store, uTable, r, "PSETCONTROLTYPE", uDef.pSetControlType));
        u.qSetTargetKind = readIntCell(store, uTable, r, "QSETTARGETKIND", uDef.qSetTargetKind);
        u.qSetTargetId = readIntCell(store, uTable, r, "QSETTARGETID", uDef.qSetTargetId);
        u.qSetControlType = static_cast<qint32>(
            readIntCell(store, uTable, r, "QSETCONTROLTYPE", uDef.qSetControlType));
        u.pRated = readDoubleCell(store, uTable, r, "PRATED", uDef.pRated);
        u.pMin = readDoubleCell(store, uTable, r, "PMIN", uDef.pMin);
        u.pMax = readDoubleCell(store, uTable, r, "PMAX", uDef.pMax);
        u.qMin = readDoubleCell(store, uTable, r, "QMIN", uDef.qMin);
        u.qMax = readDoubleCell(store, uTable, r, "QMAX", uDef.qMax);
        u.sRated = readDoubleCell(store, uTable, r, "SRATED", uDef.sRated);
        u.pDeadband = readDoubleCell(store, uTable, r, "PDEADBAND", uDef.pDeadband);
        u.qDeadband = readDoubleCell(store, uTable, r, "QDEADBAND", uDef.qDeadband);
        unitEntries.append(entry);
    }
    std::stable_sort(unitEntries.begin(), unitEntries.end(),
                     [](const UnitRowEntry &a, const UnitRowEntry &b) {
                         if (a.seqNo != b.seqNo) {
                             return a.seqNo < b.seqNo;
                         }
                         if (a.cfg.unitId != b.cfg.unitId) {
                             return a.cfg.unitId < b.cfg.unitId;
                         }
                         return a.rowId < b.rowId;
                     });
    for (int i = 0; i < unitEntries.size(); ++i) {
        pkg.units.append(unitEntries.at(i).cfg);
    }

    pkg.crc32 = PackageCodec::computePackageCrc32(pkg, &pkg.sha256);
    pkg.siteKeyProtected = false;
    *out = pkg;
    return true;
}

bool exportObjectPackageFromStore(const StudioStore *store, qint64 objectId, const QString &path,
                                  QString *error) {
    if (store == nullptr || objectId <= 0 || path.trimmed().isEmpty()) {
        return setError(error, trAgvc("导出参数无效"));
    }
    ObjectPackage pkg;
    if (!buildObjectPackageFromStore(store, objectId, &pkg, error)) {
        return false;
    }
    const ValidationCatalog catalog = buildCatalogFromStore(store);
    QVector<ValidationIssue> pkgIssues;
    if (!PackageValidator::validate(pkg, catalog, &pkgIssues)) {
        for (int i = 0; i < pkgIssues.size(); ++i) {
            if (pkgIssues.at(i).isError) {
                return setError(
                    error,
                    QStringLiteral("%1: %2").arg(pkgIssues.at(i).field, pkgIssues.at(i).message));
            }
        }
        return setError(error, trAgvc("策略包静态校验未通过，禁止导出"));
    }
    const QString targetPageKey = QStringLiteral("agvc.object:") + QString::number(objectId);
    const QVector<studio::ValidationIssue> fullIssues = validateAgvcConfig(store);
    for (int i = 0; i < fullIssues.size(); ++i) {
        if (fullIssues.at(i).level == MessageLevel::Error
            && fullIssues.at(i).pageKey == targetPageKey) {
            return setError(error, fullIssues.at(i).text);
        }
    }
    return PackageCodec::savePackageFile(path, pkg, error);
}

bool applyObjectPackageToStore(StudioStore *store, const ObjectPackage &pkg, QString *error) {
    if (store == nullptr || pkg.objectId <= 0) {
        return setError(error, trAgvc("参数无效或调节对象编号非法"));
    }
    const QString idStr = QString::number(pkg.objectId);
    const QString objTable = QStringLiteral("AGVCADJUSTOBJ");
    const QString pTable = QStringLiteral("CFGAGVCPARAM");
    const QString vTable = QStringLiteral("CFGAGVCVIRTUAL");
    const QString uTable = QStringLiteral("CFGAGVCUNIT");

    store->beginBatch();
    bool ok = true;
    const int objRow = store->findRow(objTable, QStringLiteral("AGVCADJUSTOBJID"), idStr);
    RecordRow oRow = objRow >= 0 ? store->row(objTable, objRow) : store->blankRow(objTable);
    setCell(store, objTable, &oRow, "AGVCADJUSTOBJID", idStr);
    setCell(store, objTable, &oRow, "AGVCADJUSTOBJNAME",
            pkg.objectName.trimmed().isEmpty() ? QStringLiteral("AGVC_%1").arg(pkg.objectId)
                                               : pkg.objectName.trimmed());
    setCell(store, objTable, &oRow, "AGVCADJUSTOBJTYPE",
            QString::number(pkg.objectType > 0 ? pkg.objectType : 1));
    setCell(store, objTable, &oRow, "AGCISON", QString::number(pkg.agc.enabled ? 1 : 0));
    setCell(store, objTable, &oRow, "AVCISON", QString::number(pkg.avc.enabled ? 1 : 0));
    setCell(store, objTable, &oRow, "AGVCISDEBUG", QString::number(pkg.debugMode ? 1 : 0));
    setCell(store, objTable, &oRow, "AGVCSITEID", QString::number(pkg.siteId));
    ok = ok && (objRow >= 0 ? store->updateRow(objTable, objRow, oRow, error)
                            : store->insertRow(objTable, oRow, error));

    const RecordRow pRowData = buildParamRow(store, pkg);
    const int pRow = store->findRow(pTable, QStringLiteral("AGVCADJUSTOBJID"), idStr);
    ok = ok && (pRow >= 0 ? store->updateRow(pTable, pRow, pRowData, error)
                          : store->insertRow(pTable, pRowData, error));

    const RecordRow vRowData = buildVirtualRow(store, pkg.objectId, pkg.virtualPoints);
    const int vRow = store->findRow(vTable, QStringLiteral("AGVCADJUSTOBJID"), idStr);
    ok = ok && (vRow >= 0 ? store->updateRow(vTable, vRow, vRowData, error)
                          : store->insertRow(vTable, vRowData, error));

    for (int r = store->rowCount(uTable) - 1; ok && r >= 0; --r) {
        if (readIntCell(store, uTable, r, "AGVCADJUSTOBJID", -1) == pkg.objectId) {
            ok = store->removeRow(uTable, r, error);
        }
    }
    QStringList usedIds;
    for (int i = 0; ok && i < pkg.units.size(); ++i) {
        const QString newRowId = store->suggestId(uTable, usedIds);
        usedIds.append(newRowId);
        const RecordRow uRow = buildUnitRow(store, newRowId, pkg.objectId, i, pkg.units.at(i));
        ok = store->insertRow(uTable, uRow, error);
    }

    if (!ok) {
        store->failBatch(error != nullptr ? *error : QString());
    }
    return store->endBatch(error) && ok;
}

bool createDefaultAgvcObject(StudioStore *store, const QString &name, qint64 siteId,
                             qint64 *objectIdOut, QString *error) {
    if (store == nullptr) {
        return setError(error, trAgvc("配置缓存未就绪"));
    }
    const QString objTable = QStringLiteral("AGVCADJUSTOBJ");
    const QString idStr = store->suggestId(objTable);
    const qint64 newId = idStr.toLongLong();

    ObjectPackage pkg;
    pkg.objectId = newId;
    pkg.objectName =
        name.trimmed().isEmpty() ? QStringLiteral("AGVC_%1").arg(newId) : name.trimmed();
    pkg.objectType = AdjustObjRenewableAgvc;
    pkg.siteId = siteId;
    pkg.agc.enabled = false;
    pkg.avc.enabled = false;
    pkg.debugMode = false;
    if (siteId > 0) {
        const int sRow = store->findRow(QStringLiteral("CFGSITE"), QStringLiteral("SITEID"),
                                        QString::number(siteId));
        if (sRow >= 0) {
            pkg.siteName =
                store->cell(QStringLiteral("CFGSITE"), sRow, QStringLiteral("SITENAME")).trimmed();
        }
    }

    if (!applyObjectPackageToStore(store, pkg, error)) {
        return false;
    }
    if (objectIdOut != nullptr) {
        *objectIdOut = newId;
    }
    return true;
}

bool deleteAgvcObject(StudioStore *store, qint64 objectId, QString *error) {
    if (store == nullptr || objectId <= 0) {
        return setError(error, trAgvc("参数无效或调节对象编号非法"));
    }
    const QString idStr = QString::number(objectId);
    store->beginBatch();
    bool ok = true;
    const QString uTable = QStringLiteral("CFGAGVCUNIT");
    for (int r = store->rowCount(uTable) - 1; ok && r >= 0; --r) {
        if (readIntCell(store, uTable, r, "AGVCADJUSTOBJID", -1) == objectId) {
            ok = store->removeRow(uTable, r, error);
        }
    }
    const char *const kKeyedTables[] = {"CFGAGVCVIRTUAL", "CFGAGVCPARAM", "AGVCADJUSTOBJ"};
    for (int t = 0; ok && t < 3; ++t) {
        const QString tbl = QString::fromLatin1(kKeyedTables[t]);
        const int row = store->findRow(tbl, QStringLiteral("AGVCADJUSTOBJID"), idStr);
        if (row >= 0) {
            ok = store->removeRow(tbl, row, error);
        }
    }
    if (!ok) {
        store->failBatch(error != nullptr ? *error : QString());
    }
    return store->endBatch(error) && ok;
}

}  // namespace agvc
}  // namespace arp
