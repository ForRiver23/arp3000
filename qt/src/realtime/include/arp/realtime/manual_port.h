#ifndef ARP_REALTIME_MANUAL_PORT_H
#define ARP_REALTIME_MANUAL_PORT_H

#include "arp/realtime/export.h"

#include <QHash>
#include <QString>

namespace arp {
namespace realtime {

/*
 * 人工置数与封锁的出口。实时数据窗口只通过它下发命令、读人工状态和操作结果；
 * 客户端用实时库的 writeManual、readManualPoints 和操作记录（HTOPERATIONLOG）实现，
 * 自检与样例用 MemoryManualPort。
 *
 * 点类型：1 遥测、2 遥信、3 遥脉（与实时库的 ManualPointType 一致）。
 * 动作：1 置数、2 取消置数、3 封锁、4 解除封锁（与实时库的 ManualAction 一致）。
 * 遥信的置数值：0 分、1 合、2 不定。
 */
class ARP_REALTIME_EXPORT ManualPort {
public:
    virtual ~ManualPort()
    {
    }

    // 能否下发人工操作（登录角色、实时库连接）。为假时 why 给出给操作员看的原因。
    virtual bool canOperate(QString *why) const = 0;
    // 操作人，写进操作记录。
    virtual QString operatorName() const = 0;
    // 下发一条命令。返回是否已排队；队列满、未连接等失败时 error 给出原因。
    virtual bool send(int action, int pointType, qint64 pointId, double value, QString *error) = 0;
    // 当前操作记录的最大序号。发出命令前取一次，之后用 resultSince 找这条命令的结果。
    virtual qint64 operationMark() const = 0;
    // mark 之后，这个点、这个动作的最近一条操作结果：「成功」或拒绝原因。还没有结果时返回假。
    virtual bool resultSince(qint64 mark, int action, int pointType, qint64 pointId,
                             QString *result) const = 0;
    // 一个点表里人工状态非 0 的点。states 的值是 1 置数、2 封锁。
    virtual void manualStates(int pointType, QHash<qint64, int> *states) const = 0;
};

} // namespace realtime
} // namespace arp

#endif // ARP_REALTIME_MANUAL_PORT_H
