#ifndef ARP_CANVAS_CANVAS_DOCUMENT_H
#define ARP_CANVAS_CANVAS_DOCUMENT_H

#include "arp/canvas/export.h"

#include "canvas_scene_data.h"
#include "picture_records.h"

#include <QString>

namespace arp {
namespace canvas {

class ARP_CANVAS_EXPORT CanvasDocument {
public:
    CanvasDocument();

    const PicFileInfo &picFile() const { return picFile_; }
    PicFileInfo &picFile() { return picFile_; }

    const SceneFileInfo &sceneFile() const { return sceneFile_; }
    SceneFileInfo &sceneFile() { return sceneFile_; }

    const PicEngineerInfo &engineerInfo() const { return engineerInfo_; }
    PicEngineerInfo &engineerInfo() { return engineerInfo_; }

    CanvasSceneData &sceneData() { return sceneData_; }
    const CanvasSceneData &sceneData() const { return sceneData_; }

    bool loadFromRecords(const PicFileInfo &pic,
                         const SceneFileInfo &scene,
                         const PicEngineerInfo &engineer,
                         QString *errorMessage);

    void syncQtContentFromScene();
    bool applyQtContentToScene(QString *errorMessage);

    QString displayTitle() const;

private:
    PicFileInfo picFile_;
    SceneFileInfo sceneFile_;
    PicEngineerInfo engineerInfo_;
    CanvasSceneData sceneData_;
};

} // namespace canvas
} // namespace arp

#endif
