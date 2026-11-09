#include "arp_canvas/canvas_document.h"

#include "arp_canvas/canvas_i18n.h"

namespace arp {
namespace canvas {

CanvasDocument::CanvasDocument() {}

bool CanvasDocument::loadFromRecords(const PicFileInfo &pic,
                                     const SceneFileInfo &scene,
                                     const PicEngineerInfo &engineer,
                                     QString *errorMessage)
{
    picFile_ = pic;
    sceneFile_ = scene;
    engineerInfo_ = engineer;
    return applyQtContentToScene(errorMessage);
}

void CanvasDocument::syncQtContentFromScene()
{
    picFile_.qtContent = sceneData_.toQtContent();
}

bool CanvasDocument::applyQtContentToScene(QString *errorMessage)
{
    if (!sceneData_.loadFromQtContent(picFile_.qtContent, errorMessage)) {
        return false;
    }
  sceneData_.ensureDefaultLayers();
    return true;
}

QString CanvasDocument::displayTitle() const
{
    if (!sceneFile_.picName.isEmpty()) {
        return sceneFile_.picName;
    }
    if (!picFile_.picFileName.isEmpty()) {
        return picFile_.picFileName;
    }
    return canvasTr("Unnamed Wiring Diagram");
}

} // namespace canvas
} // namespace arp
