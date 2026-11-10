#include "arp/canvas/scene_edit_command.h"

namespace arp {
namespace canvas {

SceneEditCommand::SceneEditCommand(CanvasSceneData *data,
                                   const QString &text,
                                   const CanvasSceneData &before,
                                   const CanvasSceneData &after)
    : QUndoCommand(text), m_data(data), m_before(before), m_after(after)
{
}

void SceneEditCommand::undo()
{
    if (m_data != 0) {
        *m_data = m_before;
    }
}

void SceneEditCommand::redo()
{
    if (m_data != 0) {
        *m_data = m_after;
    }
}

} // namespace canvas
} // namespace arp
