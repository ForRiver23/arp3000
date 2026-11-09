#include "arp_canvas/canvas_version_channel.h"

#include "arp_canvas/canvas_i18n.h"

namespace arp {
namespace canvas {

CanvasVersionChannel::CanvasVersionChannel(ICanvasDbSession *session) : session_(session) {}

QString CanvasVersionChannel::sqlInsertModifyLog(const VersionChannelParams &params)
{
    const QString timeText = params.dbVersion.toUTC().toString(QString::fromLatin1("yyyy-MM-dd hh:mm:ss"));
    return QString::fromLatin1(
               "INSERT INTO CFGMODIFYINDEXLOG "
               "(ID, INDEXID, MODIFYTIME, MODIFYCONTENT, SAVEHISTORY, MODIFYUSER, SAVEUSER, INDEXTYPE) "
               "VALUES (%1, %2, TO_DATE('%3', 'YYYY-MM-DD HH24:MI:SS'), '%4', %5, '%6', '%7', %8)")
        .arg(params.modifyLogId)
        .arg(params.indexId)
        .arg(timeText)
        .arg(params.modifyContent)
        .arg(params.saveHistory)
        .arg(params.modifyUser)
        .arg(params.saveUser)
        .arg(params.indexType);
}

QString CanvasVersionChannel::sqlUpsertDbModifyVersion(const VersionChannelParams &params)
{
    const QString timeText = params.dbVersion.toUTC().toString(QString::fromLatin1("yyyy-MM-dd hh:mm:ss"));
    return QString::fromLatin1(
               "UPDATE DBMODIFYVERSION SET MODIFYFLAG=%1, DBVERSION=TO_DATE('%2', 'YYYY-MM-DD HH24:MI:SS'), "
               "MODIFYRESULT=%3 WHERE ID=%4")
        .arg(params.modifyFlag)
        .arg(timeText)
        .arg(params.modifyResult)
        .arg(params.dbModifyRowId);
}

bool CanvasVersionChannel::commitPictureModify(const VersionChannelParams &params, QString *errorMessage)
{
    if (session_ == 0 || !session_->isOpen()) {
        if (errorMessage != 0) {
            *errorMessage = canvasTr("Database is not open");
        }
        return false;
    }
    if (!session_->exec(sqlInsertModifyLog(params), errorMessage)) {
        return false;
    }
    return session_->exec(sqlUpsertDbModifyVersion(params), errorMessage);
}

} // namespace canvas
} // namespace arp
