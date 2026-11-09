#include "arp_canvas/canvas_db_session.h"

#include "arp_canvas/canvas_i18n.h"
#include "arp_canvas/mock_canvas_data.h"

#include <QDateTime>
#include <QRegExp>
#include <QStringList>

namespace arp {
namespace canvas {

ICanvasDbSession::~ICanvasDbSession() {}

MockCanvasDbSession::MockCanvasDbSession() : opened_(false) {}

bool MockCanvasDbSession::open(QString *errorMessage)
{
    (void)errorMessage;
    seedDefaults();
    opened_ = true;
    return true;
}

void MockCanvasDbSession::close()
{
    opened_ = false;
}

bool MockCanvasDbSession::isOpen() const
{
    return opened_;
}

bool MockCanvasDbSession::exec(const QString &sql, QString *errorMessage)
{
    (void)errorMessage;
    if (!opened_) {
        if (errorMessage != 0) {
            *errorMessage = canvasTr("Database is not open");
        }
        return false;
    }
    executedSql_.append(sql);
    return true;
}

bool MockCanvasDbSession::query(const QString &sql,
                                 CanvasDbRowCallback callback,
                                 void *userData,
                                 QString *errorMessage)
{
    (void)sql;
    (void)callback;
    (void)userData;
    if (!opened_) {
        if (errorMessage != 0) {
            *errorMessage = canvasTr("Database is not open");
        }
        return false;
    }
    return true;
}

void MockCanvasDbSession::seedDefaults()
{
    picSeed_.picId = 9001;
    picSeed_.picFileName = QString::fromLatin1("wiring_demo.wir");
    picSeed_.picVersionInfo = QString::fromLatin1("v1");
    picSeed_.lastSaveTime = QDateTime::currentDateTimeUtc();
    picSeed_.siteId = 1;
    picSeed_.picType = 1;
    MockCanvasData::fillSamplePointTables(&analogRows_, &digitalRows_, 0, 0, 0);
}

} // namespace canvas
} // namespace arp
