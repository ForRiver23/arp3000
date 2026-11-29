#include "studio_modules.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/mock_canvas_data.h"
#include "arp/canvas/register_studio.h"
#include "arp/commcfg/register_studio.h"
#include "arp/db/database.h"
#include "arp/report/register_studio.h"
#include "arp/studio/register_studio.h"
#include "arp/studio/studio_registry.h"
#include "studio_ui.h"

#include <QDateTime>

namespace arp {
namespace studio {

void registerOtherModules(StudioRegistry *registry) {
    arp::canvas::registerStudio(registry);
    arp::report::registerStudio(registry);
    arp::commcfg::registerStudio(registry);
}

StudioProduct studioProduct() {
    StudioProduct product;
    product.title = StudioUi::tr("组态工具");
    product.program = QStringLiteral("arp_studio");
    product.summary = StudioUi::tr("数据库组态、图形组态、报表组态、通讯组态与程序化操作组态。");
    product.registerModules = [](StudioRegistry *registry) {
        registerStudio(registry);
        registerOtherModules(registry);
    };
    return product;
}

bool seedSamplePicture(arp::db::Database *db, QString *error) {
    if (db == nullptr || !db->isOpen()) {
        return true;
    }
    QList<arp::DbRow> picRows;
    QList<arp::DbRow> modRows;
    if (!db->queryRows(QStringLiteral("SELECT COUNT(*) FROM \"PICFILEINFO\""), QList<arp::DbParam>(),
                       &picRows, error) ||
        !db->queryRows(QStringLiteral("SELECT COUNT(*) FROM \"CFGMODIFYINDEXLOG\""),
                       QList<arp::DbParam>(), &modRows, error)) {
        return false;
    }
    const qint64 existingPics =
        (!picRows.isEmpty() && !picRows.first().isEmpty()) ? picRows.first().first().toInteger() : 0;
    const qint64 existingMods =
        (!modRows.isEmpty() && !modRows.first().isEmpty()) ? modRows.first().first().toInteger() : 0;
    if (existingPics > 0 || existingMods > 0) {
        return true;
    }
    arp::canvas::CanvasDocument sample;
    arp::canvas::MockCanvasData::fillSampleDocument(&sample);
    sample.syncQtContentFromScene();
    const QString now = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    QList<arp::DbParam> pic;
    pic << arp::DbParam::integerParam(1)
        << arp::DbParam::text(arp::canvas::MockCanvasData::pictureFileName())
        << arp::DbParam::text(now) << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(0)
        << arp::DbParam::bytes(sample.picFile().qtContent);
    QList<arp::DbParam> scene;
    scene << arp::DbParam::integerParam(1) << arp::DbParam::text(StudioUi::tr("合成主接线图"))
          << arp::DbParam::integerParam(0) << arp::DbParam::integerParam(1);
    return db->execParams(QStringLiteral("INSERT INTO \"PICFILEINFO\" (\"PICID\", \"PICFILENAME\", "
                                         "\"LASTSAVETIME\", \"SITEID\", \"PICTYPE\", \"QTCONTENT\") "
                                         "VALUES (?, ?, ?, ?, ?, ?)"),
                          pic, error) &&
           db->execParams(QStringLiteral("INSERT INTO \"SCENEFILEINFO\" (\"PICID\", \"PICNAME\", "
                                         "\"PICTYPE\", \"SITEID\") VALUES (?, ?, ?, ?)"),
                          scene, error);
}

}  // namespace studio
}  // namespace arp
