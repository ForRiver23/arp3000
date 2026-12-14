#ifndef ARP_CANVAS_DOCUMENT_H
#define ARP_CANVAS_DOCUMENT_H

#include "arp/canvas/export.h"

#include "scene_data.h"
#include "picture_records.h"

#include <QString>

namespace arp {
namespace canvas {

class ARP_CANVAS_EXPORT Document {
public:
    Document();

    const PicFileInfo &picFile() const { return picFile_; }
    PicFileInfo &picFile() { return picFile_; }

    const SceneFileInfo &sceneFile() const { return sceneFile_; }
    SceneFileInfo &sceneFile() { return sceneFile_; }

    const PicEngineerInfo &engineerInfo() const { return engineerInfo_; }
    PicEngineerInfo &engineerInfo() { return engineerInfo_; }

    SceneData &sceneData() { return sceneData_; }
    const SceneData &sceneData() const { return sceneData_; }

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
    SceneData sceneData_;
};

} // namespace canvas
} // namespace arp

#endif
