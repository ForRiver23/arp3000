#include "arp/canvas/document.h"

#include "arp/canvas/i18n.h"

namespace arp {
namespace canvas {

Document::Document() {}

bool Document::loadFromRecords(const PicFileInfo &pic,
                                     const SceneFileInfo &scene,
                                     const PicEngineerInfo &engineer,
                                     QString *errorMessage)
{
    picFile_ = pic;
    sceneFile_ = scene;
    engineerInfo_ = engineer;
    return applyQtContentToScene(errorMessage);
}

void Document::syncQtContentFromScene()
{
    picFile_.qtContent = sceneData_.toQtContent();
}

bool Document::applyQtContentToScene(QString *errorMessage)
{
    if (!sceneData_.loadFromQtContent(picFile_.qtContent, errorMessage)) {
        return false;
    }
  sceneData_.ensureDefaultLayers();
    return true;
}

QString Document::displayTitle() const
{
    if (!sceneFile_.picName.isEmpty()) {
        return sceneFile_.picName;
    }
    if (!picFile_.picFileName.isEmpty()) {
        return picFile_.picFileName;
    }
    return canvasTr("未命名接线图");
}

} // namespace canvas
} // namespace arp
