#include "arp/canvas/save_service.h"

#include "arp/canvas/i18n.h"
#include "arp/canvas/decision_policy_codec.h"

#include <QDateTime>

namespace arp {
namespace canvas {

SaveService::SaveService(DbSession *session) : session_(session)
{
}

QString SaveService::sqlUpdatePicFileInfo(const PicFileInfo &pic)
{
    const QString timeText = pic.lastSaveTime.toUTC().toString(QString::fromLatin1("yyyy-MM-dd hh:mm:ss"));
    const QString version = DecisionPolicyCodec::sqlEscapeRemark(pic.picVersionInfo);
    const QString fileName = DecisionPolicyCodec::sqlEscapeRemark(pic.picFileName);
    return QString::fromLatin1(
               "UPDATE PICFILEINFO SET PICFILENAME='%1', PICVERSIONINFO='%2', "
               "LASTSAVETIME=TO_DATE('%3', 'YYYY-MM-DD HH24:MI:SS'), QTCONTENT=:qt_blob "
               "WHERE PICID=%4")
        .arg(fileName)
        .arg(version)
        .arg(timeText)
        .arg(pic.picId);
}

bool SaveService::saveDocument(Document *document, QString *errorMessage)
{
    if (document == 0) {
        if (errorMessage != 0) {
            *errorMessage = canvasTr("文档为空");
        }
        return false;
    }
    if (session_ == 0) {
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

    PicEngineerInfo &engineer = document->engineerInfo();
    engineer.lastSaveTime = pic.lastSaveTime.toString(Qt::ISODate);
    engineer.picVersionInfo = pic.picVersionInfo;
    return true;
}

QString SaveService::sqlUpdateSymbolGrpPolicyRemark(qint64 policyRowId, const QString &remark)
{
    return QString::fromLatin1("UPDATE SYMBOLGRPPOLICYINFO SET REMARK='%1' WHERE ID=%2")
        .arg(DecisionPolicyCodec::sqlEscapeRemark(remark))
        .arg(policyRowId);
}

bool SaveService::saveSymbolPolicyRemark(qint64 policyRowId, const QString &remark, QString *errorMessage)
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
