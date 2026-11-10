#ifndef ARP_CANVAS_PICTURE_RECORDS_H
#define ARP_CANVAS_PICTURE_RECORDS_H

// 画面表列只来自 db/ghlxagc-scada/source/oracle_structure.sql。

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace canvas {

struct PicFileInfo {
    qint64 picId = 0;
    QString picFileName;
    QString picVersionInfo;
    QDateTime lastSaveTime;
    QByteArray picContent;
    qint64 siteId = 0;
    qint64 picType = 0;
    QByteArray qtContent;
};

struct SceneFileInfo {
    qint64 picId = 0;
    QString picName;
    QString remark;
    qint64 fileId = 0;
    qint64 picType = 0;
    qint64 siteId = 0;
};

struct PicEngineerInfo {
    qint64 picId = 0;
    QString picFileName;
    QString picVersionInfo;
    QString lastSaveTime;
    QByteArray picContent;
};

} // namespace canvas
} // namespace arp

#endif
