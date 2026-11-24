#include "arp/canvas/scene_edit.h"

#include "arp/symbols/symbol_kind.h"

#include <QHash>
#include <QSet>
#include <QVector>

#include <algorithm>
#include <cmath>

namespace arp {
namespace canvas {

namespace {

int findElementIndex(const CanvasSceneData &data, const QString &id)
{
    const QList<CanvasElement> &elements = data.elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).id == id) {
            return i;
        }
    }
    return -1;
}

int findLayerIndex(const CanvasSceneData &data, const QString &layerId)
{
    const QList<CanvasLayer> &layers = data.layers();
    for (int i = 0; i < layers.size(); ++i) {
        if (layers.at(i).id == layerId) {
            return i;
        }
    }
    return -1;
}

/* 按图元列表顺序取出 ids 中可编辑图元的下标。 */
QList<int> editableIndexes(const CanvasSceneData &data, const QStringList &ids)
{
    // 选中几千个图元时逐个在 ids 里找是平方级的，先放进集合。
    QSet<QString> wanted;
    wanted.reserve(ids.size());
    for (int i = 0; i < ids.size(); ++i) {
        wanted.insert(ids.at(i));
    }
    QSet<QString> lockedLayers;
    const QList<CanvasLayer> &layers = data.layers();
    for (int i = 0; i < layers.size(); ++i) {
        if (layers.at(i).locked) {
            lockedLayers.insert(layers.at(i).id);
        }
    }
    QList<int> result;
    const QList<CanvasElement> &elements = data.elements();
    result.reserve(qMin(ids.size(), elements.size()));
    for (int i = 0; i < elements.size(); ++i) {
        const CanvasElement &element = elements.at(i);
        if (wanted.contains(element.id) && !element.locked &&
            !lockedLayers.contains(element.layerId)) {
            result.append(i);
        }
    }
    return result;
}

/* 同前缀 id 的最大序号。前缀后不是纯数字的 id（如 layer-default）不参与计算。 */
int highestIdWithPrefix(const QString &prefix, const QStringList &existing)
{
    int highest = 0;
    for (int i = 0; i < existing.size(); ++i) {
        const QString &id = existing.at(i);
        if (!id.startsWith(prefix)) {
            continue;
        }
        bool ok = false;
        const int number = id.mid(prefix.size()).toInt(&ok);
        if (ok && number > highest) {
            highest = number;
        }
    }
    return highest;
}

/* 同前缀 id 的最大序号加一。前缀后不是纯数字的 id（如 layer-default）不参与计算。 */
QString nextIdWithPrefix(const QString &prefix, const QStringList &existing)
{
    return prefix + QString::number(highestIdWithPrefix(prefix, existing) + 1);
}

QStringList elementIdList(const CanvasSceneData &data)
{
    QStringList ids;
    ids.reserve(data.elements().size());
    for (int i = 0; i < data.elements().size(); ++i) {
        ids << data.elements().at(i).id;
    }
    return ids;
}

QStringList wireIdList(const CanvasSceneData &data)
{
    QStringList ids;
    ids.reserve(data.wires().size());
    for (int i = 0; i < data.wires().size(); ++i) {
        ids << data.wires().at(i).id;
    }
    return ids;
}

QStringList layerIdList(const CanvasSceneData &data)
{
    QStringList ids;
    ids.reserve(data.layers().size());
    for (int i = 0; i < data.layers().size(); ++i) {
        ids << data.layers().at(i).id;
    }
    return ids;
}

QStringList groupIdList(const CanvasSceneData &data)
{
    QSet<QString> seen;
    QStringList ids;
    for (int i = 0; i < data.elements().size(); ++i) {
        const QString &group = data.elements().at(i).groupId;
        if (!group.isEmpty() && !seen.contains(group)) {
            seen.insert(group);
            ids << group;
        }
    }
    return ids;
}

qreal axisPosition(const CanvasElement &element, bool horizontal)
{
    return horizontal ? element.x : element.y;
}

void setAxisPosition(CanvasElement &element, bool horizontal, qreal value)
{
    if (horizontal) {
        element.x = value;
    } else {
        element.y = value;
    }
}

qreal axisLength(const CanvasElement &element, bool horizontal)
{
    const QSizeF size = elementSize(element);
    return horizontal ? size.width() : size.height();
}

/* 不考虑旋转的原始宽高，等宽、等高时按它比较和设置。 */
qreal rawWidth(const CanvasElement &element)
{
    if (element.width > 0.0) {
        return element.width;
    }
    if (element.length > 0.0) {
        return element.length;
    }
    return kDefaultElementSize;
}

qreal rawHeight(const CanvasElement &element)
{
    return element.height > 0.0 ? element.height : kDefaultElementSize;
}

bool isBusElement(const CanvasElement &element)
{
    return element.graId == arp::symbols::SymbolKindBusbar;
}

} // namespace

QSizeF elementSize(const CanvasElement &element)
{
    const qreal w = rawWidth(element);
    const qreal h = rawHeight(element);
    if (element.rotation == 90 || element.rotation == 270) {
        return QSizeF(h, w);
    }
    return QSizeF(w, h);
}

QPointF snapToGrid(const QPointF &point, qreal step)
{
    if (step <= 0.0) {
        return point;
    }
    return QPointF(std::floor(point.x() / step + 0.5) * step, std::floor(point.y() / step + 0.5) * step);
}

bool isEditable(const CanvasSceneData &data, const CanvasElement &element)
{
    if (element.locked) {
        return false;
    }
    const int layer = findLayerIndex(data, element.layerId);
    if (layer < 0) {
        return true;
    }
    return !data.layers().at(layer).locked;
}

int moveElements(CanvasSceneData &data, const QStringList &ids, qreal dx, qreal dy)
{
    if (dx == 0.0 && dy == 0.0) {
        return 0;
    }
    const QList<int> indexes = editableIndexes(data, ids);
    QList<CanvasElement> &elements = data.elements();
    for (int i = 0; i < indexes.size(); ++i) {
        elements[indexes.at(i)].x += dx;
        elements[indexes.at(i)].y += dy;
    }
    return indexes.size();
}

int rotateElements90(CanvasSceneData &data, const QStringList &ids)
{
    const QList<int> indexes = editableIndexes(data, ids);
    QList<CanvasElement> &elements = data.elements();
    for (int i = 0; i < indexes.size(); ++i) {
        CanvasElement &element = elements[indexes.at(i)];
        element.rotation = (element.rotation + 90) % 360;
    }
    return indexes.size();
}

int flipElements(CanvasSceneData &data, const QStringList &ids, bool horizontal)
{
    const QList<int> indexes = editableIndexes(data, ids);
    QList<CanvasElement> &elements = data.elements();
    for (int i = 0; i < indexes.size(); ++i) {
        CanvasElement &element = elements[indexes.at(i)];
        if (horizontal) {
            element.flipX = !element.flipX;
        } else {
            element.flipY = !element.flipY;
        }
    }
    return indexes.size();
}

bool scaleElement(CanvasSceneData &data, const QString &id, const QSizeF &size)
{
    if (size.width() <= 0.0 || size.height() <= 0.0) {
        return false;
    }
    const int index = findElementIndex(data, id);
    if (index < 0 || !isEditable(data, data.elements().at(index))) {
        return false;
    }
    CanvasElement &element = data.elements()[index];
    if (element.width == size.width() && element.height == size.height()) {
        return false;
    }
    element.width = size.width();
    element.height = size.height();
    return true;
}

bool stretchBusElement(CanvasSceneData &data, const QString &id, qreal length)
{
    if (length <= 0.0) {
        return false;
    }
    const int index = findElementIndex(data, id);
    if (index < 0 || !isEditable(data, data.elements().at(index))) {
        return false;
    }
    CanvasElement &element = data.elements()[index];
    if (!isBusElement(element) || element.length == length) {
        return false;
    }
    element.length = length;
    return true;
}

bool setElementStyle(CanvasSceneData &data, const QString &id, const ElementStyle &style)
{
    const int index = findElementIndex(data, id);
    if (index < 0 || !isEditable(data, data.elements().at(index))) {
        return false;
    }
    CanvasElement &element = data.elements()[index];
    const bool changed = element.label != style.label || element.voltageKv != style.voltageKv
                         || element.lowVoltageKv != style.lowVoltageKv || element.handcart != style.handcart;
    if (!changed) {
        return false;
    }
    element.label = style.label;
    element.voltageKv = style.voltageKv;
    element.lowVoltageKv = style.lowVoltageKv;
    element.handcart = style.handcart;
    return true;
}

int alignElements(CanvasSceneData &data, const QStringList &ids, AlignMode mode)
{
    const QList<int> indexes = editableIndexes(data, ids);
    if (indexes.size() < 2) {
        return 0;
    }
    QList<CanvasElement> &elements = data.elements();
    qreal minLeft = 0.0;
    qreal maxRight = 0.0;
    qreal minTop = 0.0;
    qreal maxBottom = 0.0;
    for (int k = 0; k < indexes.size(); ++k) {
        const CanvasElement &element = elements.at(indexes.at(k));
        const QSizeF size = elementSize(element);
        if (k == 0) {
            minLeft = element.x;
            maxRight = element.x + size.width();
            minTop = element.y;
            maxBottom = element.y + size.height();
            continue;
        }
        minLeft = qMin(minLeft, element.x);
        maxRight = qMax(maxRight, element.x + size.width());
        minTop = qMin(minTop, element.y);
        maxBottom = qMax(maxBottom, element.y + size.height());
    }

    int changed = 0;
    for (int k = 0; k < indexes.size(); ++k) {
        CanvasElement &element = elements[indexes.at(k)];
        const QSizeF size = elementSize(element);
        qreal nx = element.x;
        qreal ny = element.y;
        switch (mode) {
        case AlignMode::Left:
            nx = minLeft;
            break;
        case AlignMode::Right:
            nx = maxRight - size.width();
            break;
        case AlignMode::HorizontalCenter:
            nx = (minLeft + maxRight) / 2.0 - size.width() / 2.0;
            break;
        case AlignMode::Top:
            ny = minTop;
            break;
        case AlignMode::Bottom:
            ny = maxBottom - size.height();
            break;
        case AlignMode::VerticalCenter:
            ny = (minTop + maxBottom) / 2.0 - size.height() / 2.0;
            break;
        }
        if (nx != element.x || ny != element.y) {
            element.x = nx;
            element.y = ny;
            ++changed;
        }
    }
    return changed;
}

int distributeElements(CanvasSceneData &data, const QStringList &ids, bool horizontal)
{
    QList<int> indexes = editableIndexes(data, ids);
    if (indexes.size() < 3) {
        return 0;
    }
    QList<CanvasElement> &elements = data.elements();
    // 按位置稳定排序，保证首尾是最靠边的两个。
    std::stable_sort(indexes.begin(), indexes.end(),
                     [&elements, horizontal](int a, int b) {
                         return axisPosition(elements.at(a), horizontal) <
                                axisPosition(elements.at(b), horizontal);
                     });

    const int last = indexes.size() - 1;
    const qreal firstEnd = axisPosition(elements.at(indexes.at(0)), horizontal)
                           + axisLength(elements.at(indexes.at(0)), horizontal);
    const qreal lastStart = axisPosition(elements.at(indexes.at(last)), horizontal);
    qreal middle = 0.0;
    for (int k = 1; k < last; ++k) {
        middle += axisLength(elements.at(indexes.at(k)), horizontal);
    }
    // 首尾固定，中间 n-1 个间距相等。
    const qreal gap = (lastStart - firstEnd - middle) / (last);

    int changed = 0;
    qreal cursor = firstEnd;
    for (int k = 1; k < last; ++k) {
        CanvasElement &element = elements[indexes.at(k)];
        const qreal position = cursor + gap;
        if (position != axisPosition(element, horizontal)) {
            setAxisPosition(element, horizontal, position);
            ++changed;
        }
        cursor = position + axisLength(element, horizontal);
    }
    return changed;
}

int equalSizeElements(CanvasSceneData &data, const QStringList &ids, bool width)
{
    const QList<int> indexes = editableIndexes(data, ids);
    if (indexes.size() < 2) {
        return 0;
    }
    QList<CanvasElement> &elements = data.elements();
    qreal target = 0.0;
    for (int k = 0; k < indexes.size(); ++k) {
        const CanvasElement &element = elements.at(indexes.at(k));
        target = qMax(target, width ? rawWidth(element) : rawHeight(element));
    }
    int changed = 0;
    for (int k = 0; k < indexes.size(); ++k) {
        CanvasElement &element = elements[indexes.at(k)];
        // 比较的是实际外形尺寸：缺省尺寸已经等于目标时不写入，不产生改动。
        if (width && isBusElement(element)) {
            if (rawWidth(element) != target) {
                element.length = target;
                ++changed;
            }
        } else if (width) {
            if (rawWidth(element) != target) {
                element.width = target;
                ++changed;
            }
        } else if (rawHeight(element) != target) {
            element.height = target;
            ++changed;
        }
    }
    return changed;
}

int restackElements(CanvasSceneData &data, const QStringList &ids, RestackMode mode)
{
    QList<CanvasElement> &elements = data.elements();
    const int count = elements.size();
    QVector<bool> selected(count, false);
    const QList<int> chosenIndexes = editableIndexes(data, ids);
    for (int k = 0; k < chosenIndexes.size(); ++k) {
        selected[chosenIndexes.at(k)] = true;
    }
    if (chosenIndexes.isEmpty()) {
        return 0;
    }
    const QStringList order = elementIdList(data);
    switch (mode) {
    case RestackMode::ToFront:
    case RestackMode::ToBack: {
        // 稳定划分：未选中的与选中的各自保持相对顺序。
        QList<CanvasElement> unselected;
        QList<CanvasElement> chosen;
        for (int i = 0; i < count; ++i) {
            (selected[i] ? chosen : unselected).append(elements.at(i));
        }
        elements = (mode == RestackMode::ToFront) ? (unselected + chosen) : (chosen + unselected);
        break;
    }
    case RestackMode::Up:
        // 自上而下逐个与后面一个未选中的图元交换，整块上移一层。
        for (int i = count - 2; i >= 0; --i) {
            if (selected[i] && !selected[i + 1]) {
                elements.swapItemsAt(i, i + 1);
                qSwap(selected[i], selected[i + 1]);
            }
        }
        break;
    case RestackMode::Down:
        for (int i = 1; i < count; ++i) {
            if (selected[i] && !selected[i - 1]) {
                elements.swapItemsAt(i, i - 1);
                qSwap(selected[i], selected[i - 1]);
            }
        }
        break;
    }
    // 返回次序真正变化的位置数；已经在顶层或底层时为 0，不入栈。
    int moved = 0;
    for (int i = 0; i < count; ++i) {
        if (elements.at(i).id != order.at(i)) {
            ++moved;
        }
    }
    return moved;
}

int groupElements(CanvasSceneData &data, const QStringList &ids, const QString &groupId)
{
    if (groupId.isEmpty()) {
        return 0;
    }
    const QList<int> indexes = editableIndexes(data, ids);
    QList<CanvasElement> &elements = data.elements();
    int changed = 0;
    for (int k = 0; k < indexes.size(); ++k) {
        CanvasElement &element = elements[indexes.at(k)];
        if (element.groupId != groupId) {
            element.groupId = groupId;
            ++changed;
        }
    }
    return changed;
}

int ungroupElements(CanvasSceneData &data, const QStringList &ids)
{
    QSet<QString> groups;
    const QList<int> chosen = editableIndexes(data, ids);
    for (int k = 0; k < chosen.size(); ++k) {
        const QString &group = data.elements().at(chosen.at(k)).groupId;
        if (!group.isEmpty()) {
            groups.insert(group);
        }
    }
    if (groups.isEmpty()) {
        return 0;
    }
    QSet<QString> lockedLayers;
    for (int i = 0; i < data.layers().size(); ++i) {
        if (data.layers().at(i).locked) {
            lockedLayers.insert(data.layers().at(i).id);
        }
    }
    QList<CanvasElement> &elements = data.elements();
    int changed = 0;
    for (int i = 0; i < elements.size(); ++i) {
        const CanvasElement &element = elements.at(i);
        if (groups.contains(element.groupId) && !element.locked &&
            !lockedLayers.contains(element.layerId)) {
            elements[i].groupId.clear();
            ++changed;
        }
    }
    return changed;
}

int setElementsLocked(CanvasSceneData &data, const QStringList &ids, bool locked)
{
    QSet<QString> wanted;
    wanted.reserve(ids.size());
    for (int i = 0; i < ids.size(); ++i) {
        wanted.insert(ids.at(i));
    }
    QList<CanvasElement> &elements = data.elements();
    int changed = 0;
    for (int i = 0; i < elements.size(); ++i) {
        if (wanted.contains(elements.at(i).id) && elements.at(i).locked != locked) {
            elements[i].locked = locked;
            ++changed;
        }
    }
    return changed;
}

int removeElements(CanvasSceneData &data, const QStringList &ids)
{
    const QList<int> indexes = editableIndexes(data, ids);
    if (indexes.isEmpty()) {
        return 0;
    }
    // 批量删除上千图元时逐个 QList::removeAt 会反复搬移尾部元素（平方级），改为单趟线性过滤。
    QList<CanvasElement> &elements = data.elements();
    QVector<bool> drop(elements.size(), false);
    QSet<QString> removed;
    removed.reserve(indexes.size());
    for (int k = 0; k < indexes.size(); ++k) {
        const int idx = indexes.at(k);
        drop[idx] = true;
        removed.insert(elements.at(idx).id);
    }
    QList<CanvasElement> keptElements;
    keptElements.reserve(elements.size() - indexes.size());
    for (int i = 0; i < elements.size(); ++i) {
        if (!drop.at(i)) {
            keptElements.append(elements.at(i));
        }
    }
    elements = keptElements;

    QList<CanvasWire> &wires = data.wires();
    QList<CanvasWire> keptWires;
    keptWires.reserve(wires.size());
    for (int i = 0; i < wires.size(); ++i) {
        const CanvasWire &wire = wires.at(i);
        if (!removed.contains(wire.fromElementId) && !removed.contains(wire.toElementId)) {
            keptWires.append(wire);
        }
    }
    wires = keptWires;

    QList<PointBinding> &bindings = data.bindings();
    QList<PointBinding> keptBindings;
    keptBindings.reserve(bindings.size());
    for (int i = 0; i < bindings.size(); ++i) {
        if (!removed.contains(bindings.at(i).elementId)) {
            keptBindings.append(bindings.at(i));
        }
    }
    bindings = keptBindings;
    return removed.size();
}

QString insertElement(CanvasSceneData &data, const CanvasElement &element)
{
    data.ensureDefaultLayers();
    CanvasElement copy = element;
    if (copy.id.isEmpty()) {
        copy.id = freshElementId(data);
    }
    if (findElementIndex(data, copy.id) >= 0) {
        return QString();
    }
    if (findLayerIndex(data, copy.layerId) < 0) {
        copy.layerId = data.layers().first().id;
    }
    data.elements().append(copy);
    return copy.id;
}

QString insertLayer(CanvasSceneData &data, const QString &name)
{
    if (name.trimmed().isEmpty()) {
        return QString();
    }
    data.ensureDefaultLayers();
    CanvasLayer layer;
    layer.id = nextIdWithPrefix(QStringLiteral("layer-"), layerIdList(data));
    layer.name = name;
    layer.visible = true;
    layer.locked = false;
    int top = 0;
    for (int i = 0; i < data.layers().size(); ++i) {
        top = qMax(top, data.layers().at(i).zOrder);
    }
    layer.zOrder = top + 1;
    data.layers().append(layer);
    return layer.id;
}

bool renameLayerById(CanvasSceneData &data, const QString &layerId, const QString &name)
{
    const int index = findLayerIndex(data, layerId);
    if (index < 0 || name.trimmed().isEmpty() || data.layers().at(index).name == name) {
        return false;
    }
    data.layers()[index].name = name;
    return true;
}

bool removeLayerById(CanvasSceneData &data, const QString &layerId)
{
    const int index = findLayerIndex(data, layerId);
    if (index < 0 || data.layers().size() <= 1) {
        return false;
    }
    const QString target = data.layers().at(index == 0 ? 1 : 0).id;
    QList<CanvasElement> &elements = data.elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).layerId == layerId) {
            elements[i].layerId = target;
        }
    }
    QList<CanvasWire> &wires = data.wires();
    for (int i = 0; i < wires.size(); ++i) {
        if (wires.at(i).layerId == layerId) {
            wires[i].layerId = target;
        }
    }
    data.layers().removeAt(index);
    return true;
}

bool setLayerVisibility(CanvasSceneData &data, const QString &layerId, bool visible)
{
    const int index = findLayerIndex(data, layerId);
    if (index < 0 || data.layers().at(index).visible == visible) {
        return false;
    }
    data.layers()[index].visible = visible;
    return true;
}

bool setLayerLock(CanvasSceneData &data, const QString &layerId, bool locked)
{
    const int index = findLayerIndex(data, layerId);
    if (index < 0 || data.layers().at(index).locked == locked) {
        return false;
    }
    data.layers()[index].locked = locked;
    return true;
}

int moveElementsToLayer(CanvasSceneData &data, const QStringList &ids, const QString &layerId)
{
    if (findLayerIndex(data, layerId) < 0) {
        return 0;
    }
    const QList<int> indexes = editableIndexes(data, ids);
    QList<CanvasElement> &elements = data.elements();
    int changed = 0;
    for (int k = 0; k < indexes.size(); ++k) {
        CanvasElement &element = elements[indexes.at(k)];
        if (element.layerId != layerId) {
            element.layerId = layerId;
            ++changed;
        }
    }
    return changed;
}

QString freshElementId(const CanvasSceneData &data)
{
    return nextIdWithPrefix(QStringLiteral("el-"), elementIdList(data));
}

QString freshGroupId(const CanvasSceneData &data)
{
    return nextIdWithPrefix(QStringLiteral("grp-"), groupIdList(data));
}

SceneClip copyElements(const CanvasSceneData &data, const QStringList &ids)
{
    SceneClip clip;
    QSet<QString> wanted;
    wanted.reserve(ids.size());
    for (int i = 0; i < ids.size(); ++i) {
        wanted.insert(ids.at(i));
    }
    QSet<QString> copied;
    copied.reserve(ids.size());
    for (int i = 0; i < data.elements().size(); ++i) {
        const CanvasElement &element = data.elements().at(i);
        if (wanted.contains(element.id)) {
            clip.elements.append(element);
            copied.insert(element.id);
        }
    }
    for (int i = 0; i < data.wires().size(); ++i) {
        const CanvasWire &wire = data.wires().at(i);
        if (copied.contains(wire.fromElementId) && copied.contains(wire.toElementId)) {
            clip.wires.append(wire);
        }
    }
    for (int i = 0; i < data.bindings().size(); ++i) {
        if (copied.contains(data.bindings().at(i).elementId)) {
            clip.bindings.append(data.bindings().at(i));
        }
    }
    return clip;
}

QStringList pasteClip(CanvasSceneData &data, const SceneClip &clip, qreal dx, qreal dy)
{
    data.ensureDefaultLayers();
    const QString fallbackLayer = data.layers().first().id;
    // 已有最大号先扫一遍，批量粘贴时顺序递增，避免逐个扫全表成平方级。
    const QString elPrefix = QStringLiteral("el-");
    const QString wirePrefix = QStringLiteral("wire-");
    const QString grpPrefix = QStringLiteral("grp-");
    int nextEl = highestIdWithPrefix(elPrefix, elementIdList(data));
    int nextWire = highestIdWithPrefix(wirePrefix, wireIdList(data));
    int nextGroup = highestIdWithPrefix(grpPrefix, groupIdList(data));
    QHash<QString, QString> elementMap;
    elementMap.reserve(clip.elements.size());
    QHash<QString, QString> groupMap;
    QStringList created;
    created.reserve(clip.elements.size());

    for (int i = 0; i < clip.elements.size(); ++i) {
        CanvasElement element = clip.elements.at(i);
        const QString newId = elPrefix + QString::number(++nextEl);
        elementMap.insert(element.id, newId);
        element.id = newId;
        element.x += dx;
        element.y += dy;
        if (findLayerIndex(data, element.layerId) < 0) {
            element.layerId = fallbackLayer;
        }
        if (!element.groupId.isEmpty()) {
            if (!groupMap.contains(element.groupId)) {
                const QString group = grpPrefix + QString::number(++nextGroup);
                groupMap.insert(element.groupId, group);
            }
            element.groupId = groupMap.value(element.groupId);
        }
        data.elements().append(element);
        created << newId;
    }
    // 吸附在端子上的直线、折线：跟着一起贴的图元换成新号，没一起贴的去掉这一端的吸附。
    for (int i = data.elements().size() - created.size(); i < data.elements().size(); ++i) {
        CanvasElement &pasted = data.elements()[i];
        pasted.startElementId = elementMap.value(pasted.startElementId);
        pasted.endElementId = elementMap.value(pasted.endElementId);
    }

    for (int i = 0; i < clip.wires.size(); ++i) {
        const CanvasWire &wire = clip.wires.at(i);
        if (!elementMap.contains(wire.fromElementId) || !elementMap.contains(wire.toElementId)) {
            continue;
        }
        CanvasWire copy = wire;
        copy.id = wirePrefix + QString::number(++nextWire);
        copy.fromElementId = elementMap.value(wire.fromElementId);
        copy.toElementId = elementMap.value(wire.toElementId);
        if (findLayerIndex(data, copy.layerId) < 0) {
            copy.layerId = fallbackLayer;
        }
        data.wires().append(copy);
    }

    for (int i = 0; i < clip.bindings.size(); ++i) {
        const PointBinding &binding = clip.bindings.at(i);
        if (!elementMap.contains(binding.elementId)) {
            continue;
        }
        PointBinding copy = binding;
        copy.elementId = elementMap.value(binding.elementId);
        data.bindings().append(copy);
    }
    return created;
}

QStringList findElementsByName(const CanvasSceneData &data, const QString &text)
{
    QStringList found;
    const QString needle = text.trimmed();
    if (needle.isEmpty()) {
        return found;
    }
    for (int i = 0; i < data.elements().size(); ++i) {
        const CanvasElement &element = data.elements().at(i);
        bool hit = element.label.contains(needle, Qt::CaseInsensitive);
        const PointBinding *binding = data.bindingForElement(element.id);
        if (!hit && binding != 0) {
            hit = binding->signalName.contains(needle, Qt::CaseInsensitive);
        }
        if (hit) {
            found << element.id;
        }
    }
    return found;
}

QStringList findElementsByPoint(const CanvasSceneData &data, PointTableKind kind, qint64 signalId)
{
    QStringList found;
    for (int i = 0; i < data.bindings().size(); ++i) {
        const PointBinding &binding = data.bindings().at(i);
        if (binding.tableKind == kind && binding.signalId == signalId) {
            found << binding.elementId;
        }
    }
    return found;
}

} // namespace canvas
} // namespace arp
