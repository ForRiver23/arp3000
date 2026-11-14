#include "arp/scada/manual_overrides.h"

#include "arp/scada/quality.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonValue>

#include <cmath>

namespace arp {
namespace scada {
namespace {

const int kFormatVersion = 1;

QString text(const char *source)
{
    return QCoreApplication::translate("ManualOverrides", source);
}

bool validPointType(qint64 type)
{
    return type == manual_point::Analog || type == manual_point::Digital
        || type == manual_point::Power;
}

bool validValue(qint64 pointType, double value)
{
    if (!std::isfinite(value)) {
        return false;
    }
    if (pointType == manual_point::Digital) {
        return value >= 0.0 && value <= 3.0 && std::floor(value) == value;
    }
    return true;
}

// 64 位整数在 JSON 里按字符串存，JSON 的数值是双精度。
QJsonObject imageJson(const ManualImage &image)
{
    QJsonObject object;
    object[QStringLiteral("present")] = image.present;
    object[QStringLiteral("value")] = image.value;
    object[QStringLiteral("status")] = QString::number(image.status);
    object[QStringLiteral("time")] = QString::number(image.timeMs);
    return object;
}

ManualImage imageOf(const QJsonObject &object)
{
    ManualImage image;
    image.present = object.value(QStringLiteral("present")).toBool();
    image.value = object.value(QStringLiteral("value")).toDouble();
    image.status = object.value(QStringLiteral("status")).toString().toLongLong();
    image.timeMs = object.value(QStringLiteral("time")).toString().toLongLong();
    return image;
}

// 取消、解除时恢复的值：人工期间最近的现场值；没有就用进入人工状态前的断面（去掉人工品质位）；
// 也没有时值不变、品质置 Invalid。
ManualImage restoredImage(const ManualPoint &point, bool *fromField)
{
    *fromField = point.field.present;
    if (point.field.present) {
        return point.field;
    }
    ManualImage image = point.original;
    if (image.present) {
        image.status &= ~(quality::Substituted | quality::Blocked);
        return image;
    }
    image = point.image;
    image.status = quality::Invalid;
    return image;
}

}  // namespace

ManualOverrides::ManualOverrides()
{
}

ManualResult ManualOverrides::apply(qint64 action, qint64 pointType, qint64 pointId, double value,
                                    qint64 timeMs, const QString &operatorName,
                                    const ManualImage &current)
{
    ManualResult result;
    result.before = current;
    const Key key(pointType, pointId);
    const QMap<Key, ManualPoint>::iterator found = m_points.find(key);
    const qint64 state = found == m_points.end() ? static_cast<qint64>(manual_state::None)
                                                 : found.value().state;
    result.state = state;
    if (!validPointType(pointType)) {
        result.message = text("点类型无效");
        return result;
    }
    switch (action) {
    case manual_action::Set: {
        if (state == manual_state::Blocked) {
            result.message = text("点已封锁，先解除封锁");
            return result;
        }
        if (!validValue(pointType, value)) {
            result.message = text("置数值无效");
            return result;
        }
        ManualPoint point = found == m_points.end() ? ManualPoint() : found.value();
        if (found == m_points.end()) {
            point.pointType = pointType;
            point.pointId = pointId;
            point.original = current;
        }
        point.state = manual_state::Set;
        point.image.present = true;
        point.image.value = value;
        point.image.status = quality::Substituted;
        point.image.timeMs = timeMs;
        point.startMs = timeMs;
        point.operatorName = operatorName;
        m_points.insert(key, point);
        result.after = point.image;
        break;
    }
    case manual_action::Block: {
        if (state == manual_state::Set) {
            result.message = text("点已置数，先取消置数");
            return result;
        }
        if (state == manual_state::Blocked) {
            result.message = text("点已封锁");
            return result;
        }
        if (!current.present) {
            result.message = text("点没有实时值，不能封锁");
            return result;
        }
        ManualPoint point;
        point.pointType = pointType;
        point.pointId = pointId;
        point.state = manual_state::Blocked;
        point.original = current;
        point.image = current;
        point.image.status = (current.status & ~quality::Substituted) | quality::Blocked;
        point.startMs = timeMs;
        point.operatorName = operatorName;
        m_points.insert(key, point);
        result.after = point.image;
        break;
    }
    case manual_action::Cancel:
    case manual_action::Unblock: {
        const qint64 wanted
            = action == manual_action::Cancel ? manual_state::Set : manual_state::Blocked;
        if (state != wanted) {
            result.message = action == manual_action::Cancel ? text("点没有置数")
                                                             : text("点没有封锁");
            return result;
        }
        result.after = restoredImage(found.value(), &result.fromField);
        m_points.erase(found);
        break;
    }
    default:
        result.message = text("操作类型无效");
        return result;
    }
    result.ok = true;
    if (action == manual_action::Set) {
        result.state = manual_state::Set;
    } else if (action == manual_action::Block) {
        result.state = manual_state::Blocked;
    } else {
        result.state = manual_state::None;
    }
    return result;
}

bool ManualOverrides::recordField(qint64 pointType, qint64 pointId, const ManualImage &field)
{
    const QMap<Key, ManualPoint>::iterator found = m_points.find(Key(pointType, pointId));
    if (found == m_points.end()) {
        return false;
    }
    found.value().field = field;
    found.value().field.present = true;
    return true;
}

void ManualOverrides::adopt(const ManualPoint &point)
{
    const Key key(point.pointType, point.pointId);
    if (!m_points.contains(key)) {
        m_points.insert(key, point);
    }
}

bool ManualOverrides::contains(qint64 pointType, qint64 pointId) const
{
    return m_points.contains(Key(pointType, pointId));
}

ManualPoint ManualOverrides::point(qint64 pointType, qint64 pointId) const
{
    return m_points.value(Key(pointType, pointId));
}

QList<ManualPoint> ManualOverrides::points() const
{
    return m_points.values();
}

int ManualOverrides::size() const
{
    return m_points.size();
}

QJsonObject ManualOverrides::toJson() const
{
    QJsonArray array;
    for (QMap<Key, ManualPoint>::const_iterator it = m_points.constBegin();
         it != m_points.constEnd(); ++it) {
        const ManualPoint &point = it.value();
        QJsonObject object;
        object[QStringLiteral("type")] = QString::number(point.pointType);
        object[QStringLiteral("id")] = QString::number(point.pointId);
        object[QStringLiteral("state")] = QString::number(point.state);
        object[QStringLiteral("image")] = imageJson(point.image);
        object[QStringLiteral("original")] = imageJson(point.original);
        object[QStringLiteral("field")] = imageJson(point.field);
        object[QStringLiteral("start")] = QString::number(point.startMs);
        object[QStringLiteral("operator")] = point.operatorName;
        array.append(object);
    }
    QJsonObject root;
    root[QStringLiteral("version")] = kFormatVersion;
    root[QStringLiteral("points")] = array;
    return root;
}

bool ManualOverrides::fromJson(const QJsonObject &object, QString *error)
{
    if (object.value(QStringLiteral("version")).toInt() != kFormatVersion
        || !object.value(QStringLiteral("points")).isArray()) {
        *error = QStringLiteral("unsupported manual override file version");
        return false;
    }
    QMap<Key, ManualPoint> loaded;
    const QJsonArray array = object.value(QStringLiteral("points")).toArray();
    for (int i = 0; i < array.size(); ++i) {
        const QJsonObject item = array.at(i).toObject();
        ManualPoint point;
        point.pointType = item.value(QStringLiteral("type")).toString().toLongLong();
        point.pointId = item.value(QStringLiteral("id")).toString().toLongLong();
        point.state = item.value(QStringLiteral("state")).toString().toLongLong();
        point.image = imageOf(item.value(QStringLiteral("image")).toObject());
        point.original = imageOf(item.value(QStringLiteral("original")).toObject());
        point.field = imageOf(item.value(QStringLiteral("field")).toObject());
        point.startMs = item.value(QStringLiteral("start")).toString().toLongLong();
        point.operatorName = item.value(QStringLiteral("operator")).toString();
        if (!validPointType(point.pointType)
            || (point.state != manual_state::Set && point.state != manual_state::Blocked)) {
            *error = QStringLiteral("manual override entry %1 is malformed").arg(i);
            return false;
        }
        loaded.insert(Key(point.pointType, point.pointId), point);
    }
    m_points.swap(loaded);
    return true;
}

}  // namespace scada
}  // namespace arp
