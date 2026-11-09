#ifndef ARP_CANVAS_CANVAS_SAVE_SERVICE_H
#define ARP_CANVAS_CANVAS_SAVE_SERVICE_H

#include "canvas_db_session.h"
#include "canvas_document.h"
#include "canvas_version_channel.h"

#include <QString>

namespace arp {
namespace canvas {

struct CanvasSaveOptions {
    QString modifyUser;
    QString saveUser;
    qint64 indexType = 2;
};

class CanvasSaveService {
public:
    CanvasSaveService(ICanvasDbSession *session, CanvasVersionChannel *versionChannel);

    bool saveDocument(CanvasDocument *document,
                      const CanvasSaveOptions &options,
                      QString *errorMessage);

    static QString sqlUpdatePicFileInfo(const PicFileInfo &pic);

private:
    ICanvasDbSession *session_;
    CanvasVersionChannel *versionChannel_;
};

} // namespace canvas
} // namespace arp

#endif
