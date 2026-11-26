#ifndef ARP_REALTIME_MEMORY_MANUAL_PORT_H
#define ARP_REALTIME_MEMORY_MANUAL_PORT_H

#include "arp/realtime/export.h"

#include "arp/realtime/manual_port.h"

#include <QHash>
#include <QList>
#include <QString>

namespace arp {
namespace realtime {

/*
 * 内存里的人工操作出口，用于样例和自检。规则与 scada 的 ManualOverrides 一致：
 * 置数与封锁互斥；取消置数、解除封锁恢复为无人工状态；被拒绝的命令也留下结果。
 */
class ARP_REALTIME_EXPORT MemoryManualPort : public ManualPort {
public:
    MemoryManualPort();

    void setOperable(bool operable, const QString &whyNot);
    void setOperatorName(const QString &name);
    // 让这个点、这个动作的下一条命令被拒绝，原因是 reason（人工状态不变）。
    void rejectNext(int action, int pointType, qint64 pointId, const QString &reason);
    // 直接设置一个点的人工状态（ManualState 的值：1 置数、2 封锁，0 无）。
    void setState(int pointType, qint64 pointId, int state);
    int commandCount() const;

    bool canOperate(QString *why) const override;
    QString operatorName() const override;
    bool send(int action, int pointType, qint64 pointId, double value, QString *error) override;
    qint64 operationMark() const override;
    bool resultSince(qint64 mark, int action, int pointType, qint64 pointId,
                     QString *result) const override;
    void manualStates(int pointType, QHash<qint64, int> *states) const override;

private:
    struct Result {
        int action;
        int pointType;
        qint64 pointId;
        QString text;
    };

    bool m_operable;
    QString m_whyNot;
    QString m_operator;
    QHash<qint64, int> m_states[4];
    QHash<QString, QString> m_rejections;
    QList<Result> m_results;
    int m_commands;
};

} // namespace realtime
} // namespace arp

#endif // ARP_REALTIME_MEMORY_MANUAL_PORT_H
