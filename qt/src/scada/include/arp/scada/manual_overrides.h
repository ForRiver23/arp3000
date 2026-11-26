#ifndef ARP_SCADA_MANUAL_OVERRIDES_H
#define ARP_SCADA_MANUAL_OVERRIDES_H

// 人工置数与封锁的运行侧（调试、对点用）。只管状态与取值，不碰实时库和数据库：
// scada 进程把人机经实时库下发的命令交给 apply，按结果写断面（值、品质、人工状态）
// 和 HTOPERATIONLOG；
// 前置送来的现场值先交给 recordField，点在人工状态时只记下最近现场值，不进运行库、不改断面。
//
//   置数（manual_action::Set）：断面写人工值，品质只留 Substituted（0x20）。
//                      已置数的点再置数改为新值。
//   取消置数（Cancel）：恢复人工期间最近一次现场值与品质；没收到过现场值时恢复置数前的
//                      断面（去掉 Substituted、Blocked）；置数前断面上也没有这个点时，
//                      值不变、品质置 Invalid。
//   封锁（Block）：冻结当前断面的值与时标，品质加 Blocked（0x10），之后不接收更新。
//   解除封锁（Unblock）：与取消置数一样恢复。
// 置数与封锁互斥：封锁中的点要先解除才能置数，置数中的点要先取消才能封锁。
// 遥信的人工值是 0 到 3 的整数（与前置写入的取值相同）。
//
// 全部人工点可以存成 JSON（toJson / fromJson），scada 用它在重启后恢复（是否恢复由本机配置决定）。

#include "arp/scada/export.h"
#include "arp/scada/records.h"

#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace scada {

// 断面上的一个值。present 为假表示没有（点不在断面里，或人工期间没收到现场值）。
struct ManualImage {
    bool present = false;
    double value = 0.0;
    qint64 status = 0;
    qint64 timeMs = 0;
};

// 一个处于人工状态的点。
struct ManualPoint {
    qint64 pointType = 0;
    qint64 pointId = 0;
    qint64 state = manual_state::None;
    // 人工期间断面上的值（置数值，或封锁时冻结的值），带写进断面的品质。
    ManualImage image;
    // 进入人工状态前断面上的值。
    ManualImage original;
    // 人工期间最近一次现场值。
    ManualImage field;
    qint64 startMs = 0;
    QString operatorName;
};

// 一条命令的执行结果。
struct ManualResult {
    bool ok = false;
    // 不接受时的原因（写 HTOPERATIONLOG.OPERATIONRESULT）。
    QString message;
    // 执行后的人工状态。
    qint64 state = manual_state::None;
    // 操作前、操作后断面上的值。after 是要写进断面的值。
    ManualImage before;
    ManualImage after;
    // 取消、解除时 after 来自人工期间收到的现场值（为假时来自进入人工状态前的断面）。
    bool fromField = false;
};

class ARP_SCADA_RUN_EXPORT ManualOverrides {
public:
    ManualOverrides();

    // 执行一条命令。current 是当前断面上的值（present 为假表示点不在断面里）。
    ManualResult apply(qint64 action, qint64 pointType, qint64 pointId, double value, qint64 timeMs,
                       const QString &operatorName, const ManualImage &current);
    // 现场值到达。点在人工状态时记下并返回真：调用方不把它交给运行库，也不改断面。
    bool recordField(qint64 pointType, qint64 pointId, const ManualImage &field);

    // 收下一个已经处于人工状态的点（由备升主时按断面上的人工状态补记录用）。已有记录的点不变。
    void adopt(const ManualPoint &point);

    bool contains(qint64 pointType, qint64 pointId) const;
    // 点不在人工状态时返回的 state 为 None。
    ManualPoint point(qint64 pointType, qint64 pointId) const;
    // 全部人工点，按点表类型、ID 排序。
    QList<ManualPoint> points() const;
    int size() const;

    QJsonObject toJson() const;
    // 读回 toJson 的结果，替换现有内容。格式不对时返回假并给出原因，现有内容不变。
    bool fromJson(const QJsonObject &object, QString *error);

private:
    typedef QPair<qint64, qint64> Key;

    QMap<Key, ManualPoint> m_points;
};

}  // namespace scada
}  // namespace arp

#endif
