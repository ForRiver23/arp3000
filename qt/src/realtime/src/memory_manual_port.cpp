#include "arp/realtime/memory_manual_port.h"

namespace arp {
namespace realtime {

namespace {

const int kActionSet = 1;
const int kActionCancel = 2;
const int kActionBlock = 3;
const int kActionUnblock = 4;
const int kStateSet = 1;
const int kStateBlocked = 2;

QString rejectionKey(int action, int pointType, qint64 pointId)
{
    return QStringLiteral("%1:%2:%3").arg(action).arg(pointType).arg(pointId);
}

} // namespace

MemoryManualPort::MemoryManualPort()
    : m_operable(true), m_operator(QStringLiteral("值班员")), m_commands(0)
{
}

void MemoryManualPort::setOperable(bool operable, const QString &whyNot)
{
    m_operable = operable;
    m_whyNot = whyNot;
}

void MemoryManualPort::setOperatorName(const QString &name)
{
    m_operator = name;
}

void MemoryManualPort::rejectNext(int action, int pointType, qint64 pointId, const QString &reason)
{
    m_rejections.insert(rejectionKey(action, pointType, pointId), reason);
}

void MemoryManualPort::setState(int pointType, qint64 pointId, int state)
{
    if (pointType < 1 || pointType > 3) {
        return;
    }
    if (state == 0) {
        m_states[pointType].remove(pointId);
    } else {
        m_states[pointType].insert(pointId, state);
    }
}

int MemoryManualPort::commandCount() const
{
    return m_commands;
}

bool MemoryManualPort::canOperate(QString *why) const
{
    if (!m_operable && why != nullptr) {
        *why = m_whyNot;
    }
    return m_operable;
}

QString MemoryManualPort::operatorName() const
{
    return m_operator;
}

bool MemoryManualPort::send(int action, int pointType, qint64 pointId, double value, QString *error)
{
    Q_UNUSED(value);
    if (!m_operable) {
        if (error != nullptr) {
            *error = m_whyNot;
        }
        return false;
    }
    if (pointType < 1 || pointType > 3) {
        if (error != nullptr) {
            *error = QStringLiteral("点类型不对");
        }
        return false;
    }
    ++m_commands;
    QString text = QStringLiteral("成功");
    const QString key = rejectionKey(action, pointType, pointId);
    const int state = m_states[pointType].value(pointId, 0);
    if (m_rejections.contains(key)) {
        text = m_rejections.value(key);
        m_rejections.remove(key);
    } else if (action == kActionSet && state == kStateBlocked) {
        text = QStringLiteral("点已封锁，先解除封锁");
    } else if (action == kActionBlock && state == kStateSet) {
        text = QStringLiteral("点已置数，先取消置数");
    } else if (action == kActionSet) {
        m_states[pointType].insert(pointId, kStateSet);
    } else if (action == kActionBlock) {
        m_states[pointType].insert(pointId, kStateBlocked);
    } else if (action == kActionCancel || action == kActionUnblock) {
        m_states[pointType].remove(pointId);
    }
    m_results.append(Result{action, pointType, pointId, text});
    return true;
}

qint64 MemoryManualPort::operationMark() const
{
    return m_results.size();
}

bool MemoryManualPort::resultSince(qint64 mark, int action, int pointType, qint64 pointId,
                                   QString *result) const
{
    for (int i = m_results.size() - 1; i >= 0 && i >= mark; --i) {
        const Result &item = m_results.at(i);
        if (item.action == action && item.pointType == pointType && item.pointId == pointId) {
            if (result != nullptr) {
                *result = item.text;
            }
            return true;
        }
    }
    return false;
}

void MemoryManualPort::manualStates(int pointType, QHash<qint64, int> *states) const
{
    if (states == nullptr) {
        return;
    }
    states->clear();
    if (pointType >= 1 && pointType <= 3) {
        *states = m_states[pointType];
    }
}

} // namespace realtime
} // namespace arp
