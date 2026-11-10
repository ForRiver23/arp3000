#ifndef ARP_CANVAS_CANVAS_VERSION_CHANNEL_H
#define ARP_CANVAS_CANVAS_VERSION_CHANNEL_H

#include "canvas_db_session.h"

#include <QDateTime>
#include <QString>

namespace arp {
namespace canvas {

// 在线改库版本通道：DBMODIFYVERSION、CFGMODIFYINDEXLOG（已有列，不造表）。
struct VersionChannelParams {
    qint64 modifyLogId = 0;
    qint64 indexId = 0;
    QString modifyContent;
    qint64 saveHistory = 1;
    QString modifyUser;
    QString saveUser;
    qint64 indexType = 0;
    qint64 dbModifyRowId = 1;
    qint64 modifyFlag = 1;
    qint64 modifyResult = 0;
    QDateTime dbVersion;
};

class CanvasVersionChannel {
public:
    explicit CanvasVersionChannel(ICanvasDbSession *session);

    bool commitPictureModify(const VersionChannelParams &params, QString *errorMessage);

    static QString sqlInsertModifyLog(const VersionChannelParams &params);
    static QString sqlUpsertDbModifyVersion(const VersionChannelParams &params);

private:
    ICanvasDbSession *session_;
};

} // namespace canvas
} // namespace arp

#endif
