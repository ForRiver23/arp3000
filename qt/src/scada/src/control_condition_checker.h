#ifndef ARP_SCADA_CONTROL_CONDITION_CHECKER_H
#define ARP_SCADA_CONTROL_CONDITION_CHECKER_H

#include <QHash>
#include <QString>
#include <QtGlobal>

#include <memory>

namespace arp {
namespace calc {
class Engine;
}
namespace db {
class Database;
}
namespace rtdb {
class RtdbMng;
}
namespace scada {

// 遥控闭锁条件（RTCONTROL.CONDITIONEXPID）服务端实时求值器。
// 启动与配置重装时从库中加载 FUNCTABLE、RTSCRIPTEXPRESSINFO（主键 SCRIPTID）与 RTCALCULATION（主键 CALCID 兜底），
// 执行时从实时库断面取点并在 arp::calc::Engine Lua 沙箱内求值。
// 遵循故障安全原则：引擎未就绪、表达式缺失、编译或运行错误、依赖测点缺失或品质不可用时均返回 false。
class ControlConditionChecker {
public:
    ControlConditionChecker();
    ~ControlConditionChecker();

    bool load(arp::db::Database *db, QString *error);
    void swap(ControlConditionChecker *other);

    // conditionExpId 为 0 或 -1 时视为未配条件直接返回 true；
    // 否则按实时库当前断面求值，返回非零有限数值为 true，其余一律返回 false 并填写 detail。
    bool evaluate(qint64 conditionExpId, const rtdb::RtdbMng *realtime, QString *detail);

private:
    void clearHandles();
    int compileCached(qint64 conditionExpId, const QString &expression, QString *error);

    std::unique_ptr<calc::Engine> m_engine;
    QHash<qint64, QString> m_expressions;
    QHash<qint64, int> m_handles;
    QHash<qint64, QString> m_compileErrors;
    bool m_loaded;

    ControlConditionChecker(const ControlConditionChecker &) = delete;
    ControlConditionChecker &operator=(const ControlConditionChecker &) = delete;
};

}  // namespace scada
}  // namespace arp

#endif
