#include "arp/canvas/scene_editor.h"

#include "arp/canvas/scene_association.h"
#include "arp/canvas/scene_edit_command.h"

#include <QUndoStack>

namespace arp {
namespace canvas {

namespace {

const CanvasElement *findElement(const CanvasSceneData &data, const QString &id)
{
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            return &data.elements().at(i);
        }
    }
    return 0;
}

} // namespace

SceneEditor::SceneEditor(CanvasSceneData *data, QObject *parent)
    : QObject(parent),
      m_data(data),
      m_stack(new QUndoStack(this)),
      m_gridStep(kDefaultGridStep)
{
    connect(m_stack, &QUndoStack::indexChanged, this, &SceneEditor::changed);
}

CanvasSceneData *SceneEditor::data() const
{
    return m_data;
}

QUndoStack *SceneEditor::undoStack() const
{
    return m_stack;
}

qreal SceneEditor::gridStep() const
{
    return m_gridStep;
}

void SceneEditor::setGridStep(qreal step)
{
    if (step > 0.0) {
        m_gridStep = step;
    }
}

bool SceneEditor::runEdit(const QString &text, const std::function<int(CanvasSceneData &)> &edit)
{
    if (m_data == 0) {
        return false;
    }
    const CanvasSceneData before = *m_data;
    if (edit(*m_data) <= 0) {
        *m_data = before;
        return false;
    }
    if (m_afterEdit) {
        m_afterEdit(*m_data);
    }
    const CanvasSceneData after = *m_data;
    m_stack->push(new SceneEditCommand(m_data, text, before, after));
    return true;
}

bool SceneEditor::edit(const QString &text, const std::function<int(CanvasSceneData &)> &change)
{
    return runEdit(text, change);
}

void SceneEditor::commitLiveEdit(const QString &text, const CanvasSceneData &before)
{
    if (m_data == 0) {
        return;
    }
    if (m_data->toQtContent() == before.toQtContent()) {
        return;
    }
    if (m_afterEdit) {
        m_afterEdit(*m_data);
    }
    const CanvasSceneData after = *m_data;
    m_stack->push(new SceneEditCommand(m_data, text, before, after));
}

void SceneEditor::setAfterEdit(const std::function<int(CanvasSceneData &)> &tidy)
{
    m_afterEdit = tidy;
}

bool SceneEditor::move(const QStringList &ids, qreal dx, qreal dy)
{
    return runEdit(tr("移动"), [ids, dx, dy](CanvasSceneData &d) -> int { return moveElements(d, ids, dx, dy); });
}

bool SceneEditor::nudge(const QStringList &ids, int cellsX, int cellsY)
{
    const qreal step = m_gridStep;
    return runEdit(tr("微调"), [ids, step, cellsX, cellsY](CanvasSceneData &d) -> int {
        return moveElements(d, ids, cellsX * step, cellsY * step);
    });
}

bool SceneEditor::rotate90(const QStringList &ids)
{
    return runEdit(tr("旋转 90 度"), [ids](CanvasSceneData &d) -> int { return rotateElements90(d, ids); });
}

bool SceneEditor::flip(const QStringList &ids, bool horizontal)
{
    return runEdit(horizontal ? tr("水平翻转") : tr("垂直翻转"),
                   [ids, horizontal](CanvasSceneData &d) -> int { return flipElements(d, ids, horizontal); });
}

bool SceneEditor::scale(const QString &id, const QSizeF &size)
{
    return runEdit(tr("缩放"), [id, size](CanvasSceneData &d) -> int { return scaleElement(d, id, size) ? 1 : 0; });
}

bool SceneEditor::stretchBus(const QString &id, qreal length)
{
    return runEdit(tr("母线拉长"),
                   [id, length](CanvasSceneData &d) -> int { return stretchBusElement(d, id, length) ? 1 : 0; });
}

bool SceneEditor::setStyle(const QString &id, const ElementStyle &style)
{
    return runEdit(tr("修改样式"), [id, style](CanvasSceneData &d) -> int {
        return setElementStyle(d, id, style) ? 1 : 0;
    });
}

QString SceneEditor::addElement(const CanvasElement &element)
{
    QString created;
    runEdit(tr("添加图元"), [element, &created](CanvasSceneData &d) -> int {
        created = insertElement(d, element);
        return created.isEmpty() ? 0 : 1;
    });
    return created;
}

bool SceneEditor::deleteElements(const QStringList &ids)
{
    return runEdit(tr("删除"), [ids](CanvasSceneData &d) -> int { return removeElements(d, ids); });
}

SceneClip SceneEditor::copy(const QStringList &ids) const
{
    return copyElements(*m_data, ids);
}

bool SceneEditor::cut(const QStringList &ids, SceneClip *clip)
{
    if (clip == 0) {
        return false;
    }
    const SceneClip copied = copy(ids);
    if (copied.elements.isEmpty() || !deleteElements(ids)) {
        return false;
    }
    *clip = copied;
    return true;
}

bool SceneEditor::paste(const SceneClip &clip)
{
    if (clip.elements.isEmpty()) {
        return false;
    }
    const qreal step = m_gridStep;
    return runEdit(tr("粘贴"), [clip, step](CanvasSceneData &d) -> int {
        return pasteClip(d, clip, step, step).size();
    });
}

bool SceneEditor::align(const QStringList &ids, AlignMode mode)
{
    return runEdit(tr("对齐"), [ids, mode](CanvasSceneData &d) -> int { return alignElements(d, ids, mode); });
}

bool SceneEditor::distribute(const QStringList &ids, bool horizontal)
{
    return runEdit(tr("等距分布"),
                   [ids, horizontal](CanvasSceneData &d) -> int { return distributeElements(d, ids, horizontal); });
}

bool SceneEditor::equalSize(const QStringList &ids, bool width)
{
    return runEdit(width ? tr("等宽") : tr("等高"),
                   [ids, width](CanvasSceneData &d) -> int { return equalSizeElements(d, ids, width); });
}

bool SceneEditor::restack(const QStringList &ids, RestackMode mode)
{
    return runEdit(tr("调整层次"), [ids, mode](CanvasSceneData &d) -> int { return restackElements(d, ids, mode); });
}

bool SceneEditor::group(const QStringList &ids)
{
    const QString groupId = freshGroupId(*m_data);
    return runEdit(tr("组合"), [ids, groupId](CanvasSceneData &d) -> int { return groupElements(d, ids, groupId); });
}

bool SceneEditor::ungroup(const QStringList &ids)
{
    return runEdit(tr("取消组合"), [ids](CanvasSceneData &d) -> int { return ungroupElements(d, ids); });
}

bool SceneEditor::setLocked(const QStringList &ids, bool locked)
{
    return runEdit(locked ? tr("锁定") : tr("解锁"),
                   [ids, locked](CanvasSceneData &d) -> int { return setElementsLocked(d, ids, locked); });
}

QString SceneEditor::addLayer(const QString &name)
{
    QString created;
    runEdit(tr("新建图层"), [name, &created](CanvasSceneData &d) -> int {
        created = insertLayer(d, name);
        return created.isEmpty() ? 0 : 1;
    });
    return created;
}

bool SceneEditor::renameLayer(const QString &layerId, const QString &name)
{
    return runEdit(tr("重命名图层"), [layerId, name](CanvasSceneData &d) -> int {
        return renameLayerById(d, layerId, name) ? 1 : 0;
    });
}

bool SceneEditor::removeLayer(const QString &layerId)
{
    return runEdit(tr("删除图层"), [layerId](CanvasSceneData &d) -> int { return removeLayerById(d, layerId) ? 1 : 0; });
}

bool SceneEditor::setLayerVisible(const QString &layerId, bool visible)
{
    return runEdit(visible ? tr("显示图层") : tr("隐藏图层"), [layerId, visible](CanvasSceneData &d) -> int {
        return setLayerVisibility(d, layerId, visible) ? 1 : 0;
    });
}

bool SceneEditor::setLayerLocked(const QString &layerId, bool locked)
{
    return runEdit(locked ? tr("锁定图层") : tr("解锁图层"), [layerId, locked](CanvasSceneData &d) -> int {
        return setLayerLock(d, layerId, locked) ? 1 : 0;
    });
}

bool SceneEditor::moveToLayer(const QStringList &ids, const QString &layerId)
{
    return runEdit(tr("移到图层"), [ids, layerId](CanvasSceneData &d) -> int {
        return moveElementsToLayer(d, ids, layerId);
    });
}

bool SceneEditor::bindPoint(const QString &elementId, const PointBinding &binding, QString *reason)
{
    if (m_data == 0) {
        return false;
    }
    const CanvasElement *element = findElement(*m_data, elementId);
    if (element == 0) {
        if (reason != 0) {
            *reason = tr("图元不存在");
        }
        return false;
    }
    if (!isEditable(*m_data, *element)) {
        if (reason != 0) {
            *reason = tr("图元或所在图层已锁定");
        }
        return false;
    }
    if (!bindingAllowed(*element, binding.tableKind, reason)) {
        return false;
    }
    PointBinding bound = binding;
    bound.elementId = elementId;
    return runEdit(tr("绑定点"), [bound](CanvasSceneData &d) -> int { return applyPointBinding(d, bound) ? 1 : 0; });
}

bool SceneEditor::clearBinding(const QString &elementId)
{
    return runEdit(tr("清除绑定"), [elementId](CanvasSceneData &d) -> int {
        const CanvasElement *element = findElement(d, elementId);
        if (element == 0 || !isEditable(d, *element) || d.bindingForElement(elementId) == 0) {
            return 0;
        }
        d.removeBinding(elementId);
        return 1;
    });
}

bool SceneEditor::setDecisionSignal(const QString &elementId,
                                    const ElementDecisionConfig &decision,
                                    const PointBinding &binding)
{
    PointBinding bound = binding;
    bound.elementId = elementId;
    return runEdit(tr("设置决策信号"), [elementId, decision, bound](CanvasSceneData &d) -> int {
        const CanvasElement *element = findElement(d, elementId);
        if (element == 0 || !isEditable(d, *element)) {
            return 0;
        }
        return applyDecisionSignal(d, elementId, decision, bound) ? 1 : 0;
    });
}

} // namespace canvas
} // namespace arp
