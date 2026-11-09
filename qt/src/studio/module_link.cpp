#include "module_link.h"

#include "store.h"
#include "studio_link_api.h"
#include "studio_modules.h"
#include "studio_ui.h"

#include <QStringList>

#if ARP_STUDIO_HAS_MODEL
#include "arp_model.h"
#endif
#if ARP_STUDIO_HAS_ACQUIRE
#include "arp_acquire.h"
#endif
#if ARP_STUDIO_HAS_STANDBY
#include "arp_standby.h"
#endif
#if ARP_STUDIO_HAS_DB
#include "arp_db.h"
#endif

namespace {

int addRow(void* ctx, const char* tableName) {
    StudioStore* store = static_cast<StudioStore*>(ctx);
    if (store == nullptr || tableName == nullptr) {
        return -1;
    }
    return store->externalAddRow(QString::fromUtf8(tableName));
}

int setCell(void* ctx, const char* tableName, int row, const char* columnName, const char* value) {
    StudioStore* store = static_cast<StudioStore*>(ctx);
    if (store == nullptr || tableName == nullptr || columnName == nullptr) {
        return -1;
    }
    const QString text = value == nullptr ? QString() : QString::fromUtf8(value);
    return store->externalSetCell(QString::fromUtf8(tableName), row,
                                  QString::fromUtf8(columnName), text);
}

int addMessage(void* ctx, const char* timeText, const char* direction, const char* moduleName,
               const char* netName, const char* category, const char* hexText) {
    StudioStore* store = static_cast<StudioStore*>(ctx);
    if (store == nullptr) {
        return -1;
    }
    MessageRecord message;
    message.timeText = QString::fromUtf8(timeText == nullptr ? "" : timeText);
    message.direction = QString::fromUtf8(direction == nullptr ? "" : direction);
    message.moduleName = QString::fromUtf8(moduleName == nullptr ? "" : moduleName);
    message.netName = QString::fromUtf8(netName == nullptr ? "" : netName);
    message.category = QString::fromUtf8(category == nullptr ? "" : category);
    message.hexText = QString::fromUtf8(hexText == nullptr ? "" : hexText);
    return store->externalAddMessage(message);
}

int setDb(void* ctx, const char* driver, const char* libraryName, const char* host,
          const char* port, const char* databaseName, const char* userName) {
    StudioStore* store = static_cast<StudioStore*>(ctx);
    if (store == nullptr) {
        return -1;
    }
    DbSettings settings;
    settings.driver = QString::fromUtf8(driver == nullptr ? "" : driver);
    settings.library = QString::fromUtf8(libraryName == nullptr ? "" : libraryName);
    settings.host = QString::fromUtf8(host == nullptr ? "" : host);
    settings.port = QString::fromUtf8(port == nullptr ? "" : port);
    settings.databaseName = QString::fromUtf8(databaseName == nullptr ? "" : databaseName);
    settings.user = QString::fromUtf8(userName == nullptr ? "" : userName);
    store->externalSetDb(settings);
    return 0;
}

ArpStudioSink makeSink(StudioStore* store) {
    ArpStudioSink sink;
    sink.ctx = store;
    sink.add_row = addRow;
    sink.set_cell = setCell;
    sink.add_message = addMessage;
    sink.set_db = setDb;
    return sink;
}

#if ARP_STUDIO_CALL_MODEL
extern "C" int arp_studio_import_model(ArpStudioSink* sink);
#endif
#if ARP_STUDIO_CALL_ACQUIRE
extern "C" int arp_studio_import_acquire(ArpStudioSink* sink);
#endif
#if ARP_STUDIO_CALL_STANDBY
extern "C" int arp_studio_import_standby(ArpStudioSink* sink);
#endif
#if ARP_STUDIO_CALL_DB
extern "C" int arp_studio_import_db(ArpStudioSink* sink);
#endif

}  // namespace

void linkExternalModules(StudioStore* store) {
    if (store == nullptr) {
        return;
    }
    QStringList notes;
    ArpStudioSink sink = makeSink(store);
    const int before = store->externalTouches();

#if ARP_STUDIO_CALL_MODEL
    arp_studio_import_model(&sink);
    notes.append(QString::fromLatin1("arp_model"));
#elif ARP_STUDIO_HAS_MODEL
    notes.append(StudioUi::tr("arp_model headers are included"));
#endif
#if ARP_STUDIO_CALL_ACQUIRE
    arp_studio_import_acquire(&sink);
    notes.append(QString::fromLatin1("arp_acquire"));
#elif ARP_STUDIO_HAS_ACQUIRE
    notes.append(StudioUi::tr("arp_acquire headers are included"));
#endif
#if ARP_STUDIO_CALL_STANDBY
    arp_studio_import_standby(&sink);
    notes.append(QString::fromLatin1("arp_standby"));
#elif ARP_STUDIO_HAS_STANDBY
    notes.append(StudioUi::tr("arp_standby headers are included"));
#endif
#if ARP_STUDIO_CALL_DB
    arp_studio_import_db(&sink);
    notes.append(QString::fromLatin1("arp_db"));
#elif ARP_STUDIO_HAS_DB
    notes.append(StudioUi::tr("arp_db headers are included"));
#endif

    if (notes.isEmpty()) {
        Q_UNUSED(sink);
        return;
    }
    QString text = notes.join(QString::fromLatin1("；"));
    if (store->externalTouches() == before) {
        text += StudioUi::tr("; data is still the in-memory sample");
    }
    store->setSourceText(text);
    Q_UNUSED(sink);
}
