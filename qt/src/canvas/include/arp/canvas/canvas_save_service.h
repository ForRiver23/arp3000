#ifndef ARP_CANVAS_CANVAS_SAVE_SERVICE_H
#define ARP_CANVAS_CANVAS_SAVE_SERVICE_H

#include "arp/canvas/export.h"

#include "canvas_db_session.h"
#include "canvas_document.h"

#include <QString>

namespace arp {
namespace canvas {

// 画布在内存会话里保存画面与策略。改库版本记录不在这里写：组态工具画面页存真库时
// （PictureRepository）经在线修改统一入口 arp::operate::OnlineModifyLog 记版本。
class ARP_CANVAS_EXPORT CanvasSaveService {
public:
    explicit CanvasSaveService(ICanvasDbSession *session);

    bool saveDocument(CanvasDocument *document, QString *errorMessage);

    static QString sqlUpdatePicFileInfo(const PicFileInfo &pic);
    static QString sqlUpdateSymbolGrpPolicyRemark(qint64 policyRowId, const QString &remark);

    bool saveSymbolPolicyRemark(qint64 policyRowId, const QString &remark, QString *errorMessage);

private:
    ICanvasDbSession *session_;
};

} // namespace canvas
} // namespace arp

#endif
