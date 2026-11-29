#ifndef ARP_SCADA_SCADA_CONFIG_SOURCE_H
#define ARP_SCADA_SCADA_CONFIG_SOURCE_H

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace db { class Database; }

namespace scada {

class ScadaRuntime;

// 在线改了配置后重装的结果。新加的点要由调用方从断面接值（ScadaProcess::adoptImages）。
struct ScadaReloadReport {
    QVector<qint64> addedAnalogs;
    QVector<qint64> addedDigitals;
    int removedAnalogs = 0;
    int removedDigitals = 0;
    int removedControls = 0;
};

// 点表与限值的装载源：经 arp_config 从数据库读出，灌入 ScadaRuntime。
// 装载失败时运行库不做任何改动，错误说明放在 error 里。
class ScadaConfigSource {
public:
    // 装载用到的表（在线改了配置时，改了这些表才重装，见 arp/operate/config_watch.h）。
    static QStringList tables();

    static bool load(arp::db::Database *db, ScadaRuntime *runtime, QString *error);
    // 在线改了配置后重装：已有的点、遥控原地换配置（运行状态留着，ScadaRuntime::reconfigureAnalog 等），
    // 新的加进来，库里没有了的删掉，系统参数换新。读库失败时运行库不动。
    static bool reload(arp::db::Database *db, ScadaRuntime *runtime, ScadaReloadReport *report,
                       QString *error);
    // 轻量热刷新标志牌模板与当前在线挂牌（CFGSIGNMODEL + HISSIGNDATA）：遥控受理前同步核对，消除配置轮询窗口。
    // 读库失败时保持运行库已有挂牌缓存不变。
    static bool reloadActiveSigns(arp::db::Database *db, ScadaRuntime *runtime, QString *error);
};

} // namespace scada
} // namespace arp

#endif
