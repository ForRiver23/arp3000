#include "arp/canvas/canvas_save_service.h"

#include "arp/canvas/canvas_i18n.h"
#include "arp/canvas/decision_policy_codec.h"

#include <QDateTime>

namespace arp {
namespace canvas {

CanvasSaveService::CanvasSaveService(ICanvasDbSession *session, CanvasVersionChannel *versionChannel)
    : session_(session), versionChannel_(versionChannel)
{
}

QString CanvasSaveService::sqlUpdatePicFileInfo(const PicFileInfo &pic)
{
    const QString timeText = pic.lastSaveTime.toUTC().toString(QString::fromLatin1("yyyy-MM-dd hh:mm:ss"));
    const QString version = pic.picVersionInfo;
    const QString fileName = pic.picFileName;
    return QString::fromLatin1(
               "UPDATE PICFILEINFO SET PICFILENAME='%1', PICVERSIONINFO='%2', "
               "LASTSAVETIME=TO_DATE('%3', 'YYYY-MM-DD HH24:MI:SS'), QTCONTENT=:qt_blob "
               "WHERE PICID=%4")
        .arg(fileName)
        .arg(version)
        .arg(timeText)
        .arg(pic.picId);
}

bool CanvasSaveService::saveDocument(CanvasDocument *document,
                                     const CanvasSaveOptions &options,
                                     QString *errorMessage)
{
    if (document == 0) {
        if (errorMessage != 0) {
            *errorMessage = canvasTr("文档为空");
        }
        return false;
    }
    if (session_ == 0 || versionChannel_ == 0) {
        if (errorMessage != 0) {
            *errorMessage = canvasTr("未配置数据库会话");
        }
        return false;
    }

    document->syncQtContentFromScene();
    PicFileInfo &pic = document->picFile();
    pic.lastSaveTime = QDateTime::currentDateTimeUtc();

    if (!session_->exec(sqlUpdatePicFileInfo(pic), errorMessage)) {
        return false;
    }

    VersionChannelParams params;
    params.modifyLogId = QDateTime::currentMSecsSinceEpoch() % 1000000000LL;
    params.indexId = pic.picId;
    params.modifyContent = canvasTr("画布保存");
    params.saveHistory = 1;
    params.modifyUser = options.modifyUser;
    params.saveUser = options.saveUser;
    params.indexType = options.indexType;
    params.dbVersion = pic.lastSaveTime;
    params.modifyFlag = 1;
    params.modifyResult = 0;

    if (!versionChannel_->commitPictureModify(params, errorMessage)) {
        return false;
    }

    PicEngineerInfo &engineer = document->engineerInfo();
    engineer.lastSaveTime = pic.lastSaveTime.toString(Qt::ISODate);
    engineer.picVersionInfo = pic.picVersionInfo;
    return true;
}

QString CanvasSaveService::sqlUpdateSymbolGrpPolicyRemark(qint64 policyRowId, const QString &remark)
{
    return QString::fromLatin1("UPDATE SYMBOLGRPPOLICYINFO SET REMARK='%1' WHERE ID=%2")
        .arg(DecisionPolicyCodec::sqlEscapeRemark(remark))
        .arg(policyRowId);
}

bool CanvasSaveService::saveSymbolPolicyRemark(qint64 policyRowId, const QString &remark, QString *errorMessage)
{
    if (session_ == 0) {
        if (errorMessage != 0) {
            *errorMessage = canvasTr("未配置数据库会话");
        }
        return false;
    }
    return session_->exec(sqlUpdateSymbolGrpPolicyRemark(policyRowId, remark), errorMessage);
}

} // namespace canvas
} // namespace arp
