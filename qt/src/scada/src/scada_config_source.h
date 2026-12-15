#ifndef ARP_SCADA_SCADA_CONFIG_SOURCE_H
#define ARP_SCADA_SCADA_CONFIG_SOURCE_H

#include "arp/operate/config_watch.h"
#include "arp/scada/records.h"

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace db { class Database; }

namespace scada {

class ScadaRuntime;

// 在线改了配置后重装的结果。新加的点要由调用方从断面接值（ScadaProcess::adoptImages）；
// 变更的遥测点号（含新增与修改）供调用方精准同步断面 BREAKLIMIT，避免全量扫 10 万点。
struct ScadaReloadReport {
    QVector<qint64> addedAnalogs;
    QVector<qint64> addedDigitals;
    QVector<qint64> modifiedAnalogs;
    int removedAnalogs = 0;
    int removedDigitals = 0;
    int removedControls = 0;
    int removedSetpoints = 0;
    bool signsChanged = false;
};

// 后台线程预装的紧凑全量配置快照：不含 QObject 线程亲和，主线程拿到后一次性原子应用到 ScadaRuntime。
struct ScadaConfigSnapshot {
    QVector<RtAnalog> analogs;
    QVector<RtDigital> digitals;
    QVector<RtControl> controls;
    QVector<ArpSet> setpoints;
    QVector<CfgUnitModel> unitModels;
    QVector<RtUnit> units;
    SysInfo sysInfo;
    QVector<CfgBay> bays;
    QVector<CfgEquip> equips;
    QVector<CfgSignModel> signModels;
    QVector<ActiveSign> activeSigns;
    quint64 signFingerprint = 0;
};

// 点表与限值的装载源：经 arp_config 从数据库读出，灌入 ScadaRuntime。
// 装载失败时运行库不做任何改动，错误说明放在 error 里。
class ScadaConfigSource {
public:
    // 装载用到的表（在线改了配置时，改了这些表才重装，见 arp/operate/config_watch.h）。
    static QStringList tables();

    static bool load(arp::db::Database *db, ScadaRuntime *runtime, QString *error,
                     quint64 *signFingerprintOut = nullptr);
    // 读取全量紧凑配置快照（可在后台工作线程独立连接上调用）。
    static bool loadSnapshot(arp::db::Database *db, ScadaConfigSnapshot *snapshot, QString *error);
    // 把预装好的全量快照原子应用到运行库（主线程调用）。
    static void applySnapshot(const ScadaConfigSnapshot &snapshot, ScadaRuntime *runtime,
                              ScadaReloadReport *report);
    // 在线改了配置后重装：已有的点、遥控原地换配置（运行状态留着，ScadaRuntime::reconfigureAnalog 等），
    // 新的加进来，库里没有了的删掉，系统参数换新。读库失败时运行库不动。
    static bool reload(arp::db::Database *db, ScadaRuntime *runtime, ScadaReloadReport *report,
                       QString *error);
    // 判断给定记录级变更明细是否支持零停顿记录级增量重装。
    static bool canApplyIncremental(const QVector<operate::ConfigChangeRecord> &records);
    // 按 RTMODIFYONLINE 记录级明细（TABLENAME + RECORDID）精准查询受影响主键并原地修补运行库。
    // wfHintsChanged 输出本次是否触及五防规则/提示表（决定是否需要刷新 WfRuleHint）。
    static bool applyIncremental(arp::db::Database *db,
                                 const QVector<operate::ConfigChangeRecord> &records,
                                 ScadaRuntime *runtime, ScadaReloadReport *report,
                                 bool *wfHintsChanged, QString *error);
    // 轻量热刷新标志牌模板与当前在线挂牌（CFGSIGNMODEL + HISSIGNDATA）：遥控受理前同步核对，消除配置轮询窗口。
    // 读库失败时保持运行库已有挂牌缓存不变；fingerprintOut 非空时返回当前挂牌快照指纹供门铃判变。
    static bool reloadActiveSigns(arp::db::Database *db, ScadaRuntime *runtime, QString *error,
                                  quint64 *fingerprintOut = nullptr,
                                  QVector<CfgSignModel> *modelsOut = nullptr,
                                  QVector<ActiveSign> *signsOut = nullptr);
    static quint64 signFingerprint(const QVector<CfgSignModel> &models,
                                   const QVector<ActiveSign> &signs);
};

} // namespace scada
} // namespace arp

#endif
