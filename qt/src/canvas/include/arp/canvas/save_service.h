#ifndef ARP_CANVAS_SAVE_SERVICE_H
#define ARP_CANVAS_SAVE_SERVICE_H

#include "arp/canvas/export.h"

#include "db_session.h"
#include "document.h"

#include <QString>

namespace arp {
namespace canvas {

// 画布在内存会话里保存画面与策略。改库版本记录不在这里写：组态工具画面页存真库时
// （PictureRepository）经在线修改统一入口 arp::operate::OnlineModifyLog 记版本。
class ARP_CANVAS_EXPORT SaveService {
public:
    explicit SaveService(DbSession *session);

    bool saveDocument(Document *document, QString *errorMessage);

    static QString sqlUpdatePicFileInfo(const PicFileInfo &pic);
    static QString sqlUpdateSymbolGrpPolicyRemark(qint64 policyRowId, const QString &remark);

    bool saveSymbolPolicyRemark(qint64 policyRowId, const QString &remark, QString *errorMessage);

private:
    DbSession *session_;
};

} // namespace canvas
} // namespace arp

#endif
