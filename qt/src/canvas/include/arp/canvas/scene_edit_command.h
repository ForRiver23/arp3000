#ifndef ARP_CANVAS_SCENE_EDIT_COMMAND_H
#define ARP_CANVAS_SCENE_EDIT_COMMAND_H

#include "arp/canvas/export.h"

#include "arp/canvas/canvas_scene_data.h"

#include <QUndoCommand>

namespace arp {
namespace canvas {

/* 一次画布修改的撤销命令。保存修改前后的整份画面状态；数据类型隐式共享，入栈的开销很小。
 * 撤销和重做都整体替换，因此每个图元、连线、绑点、图层都逐项回到修改前或修改后的值。 */
class ARP_CANVAS_EXPORT SceneEditCommand : public QUndoCommand {
public:
    SceneEditCommand(CanvasSceneData *data,
                     const QString &text,
                     const CanvasSceneData &before,
                     const CanvasSceneData &after);

    void undo() override;
    void redo() override;

private:
    CanvasSceneData *m_data;
    CanvasSceneData m_before;
    CanvasSceneData m_after;
};

} // namespace canvas
} // namespace arp

#endif
