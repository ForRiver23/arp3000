#include "studio_mount.h"

#include "studio_external.h"
#include "studio_style.h"
#include "studio_ui.h"

#include <QEvent>
#include <QLabel>
#include <QVBoxLayout>

#if ARP_STUDIO_HAS_PROTO_PAGE
#include "proto_monitor_page.h"
#endif
#if ARP_STUDIO_HAS_COMMCFG
#include "commcfg_page.h"
#endif
#if ARP_STUDIO_HAS_DBCFG
#include "dbcfg_page.h"
#endif
#if ARP_STUDIO_HAS_DBMAINT
#include "dbmaint_page.h"
#endif
#if ARP_STUDIO_HAS_REALTIME
#include "realtime_page.h"
#endif

namespace {

enum MountKind {
    MountMessages = 0,
    MountPorts = 1,
    MountDatabase = 2,
    MountDbMaint = 3,
    MountRealtime = 4
};

class StudioMountHost : public QWidget {
public:
    StudioMountHost(MountKind kind, const char* objectName, QWidget* parent)
        : QWidget(parent),
          m_kind(kind),
          m_heading(nullptr),
          m_body(nullptr) {
        setObjectName(QString::fromLatin1(objectName));
        m_heading = new QLabel(this);
        m_heading->setWordWrap(true);
        m_body = new QLabel(this);
        m_body->setWordWrap(true);
        QVBoxLayout* layout = new QVBoxLayout(this);
        StudioStyle::polish(layout);
        layout->addWidget(m_heading);
        layout->addWidget(m_body);
        layout->addStretch(1);
        retranslate();
    }

protected:
    void changeEvent(QEvent* event) override {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::LanguageChange) {
            retranslate();
        }
    }

private:
    void retranslate() {
        if (m_kind == MountMessages) {
            m_heading->setText(StudioUi::tr("Message monitor"));
            m_body->setText(StudioUi::tr("Mounted from arp_proto_page. This shell does not implement the monitor."));
        } else if (m_kind == MountPorts) {
            m_heading->setText(StudioUi::tr("Communication ports"));
            m_body->setText(StudioUi::tr("Mounted from arp_commcfg. This shell does not implement the port page."));
        } else if (m_kind == MountDatabase) {
            m_heading->setText(StudioUi::tr("Database"));
            m_body->setText(StudioUi::tr("Mounted from arp_dbcfg. This shell does not implement the database page."));
        } else if (m_kind == MountDbMaint) {
            m_heading->setText(StudioUi::tr("Database maintenance"));
            m_body->setText(StudioUi::tr("Mounted from arp_dbmaint. This shell does not implement import, export, upgrade, backup, or cleanup."));
        } else {
            m_heading->setText(StudioUi::tr("Realtime data"));
            m_body->setText(StudioUi::tr("Mounted from arp_realtime. This shell does not implement the six tabs."));
        }
    }

    MountKind m_kind;
    QLabel* m_heading;
    QLabel* m_body;
};

#if ARP_STUDIO_HAS_PROTO_PAGE || ARP_STUDIO_HAS_COMMCFG || ARP_STUDIO_HAS_DBCFG || ARP_STUDIO_HAS_DBMAINT || ARP_STUDIO_HAS_REALTIME
QWidget* embedPage(QWidget* parent, const char* objectName, QWidget* inner) {
    QWidget* host = new QWidget(parent);
    host->setObjectName(QString::fromLatin1(objectName));
    QVBoxLayout* layout = new QVBoxLayout(host);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(inner);
    return host;
}
#endif

}  // namespace

QWidget* createMessageMount(QWidget* parent) {
#if ARP_STUDIO_HAS_PROTO_PAGE
    arp::proto_page::ProtoMonitorPage* page = new arp::proto_page::ProtoMonitorPage(parent);
    page->loadDemoRecords();
    return embedPage(parent, "page.messages", page);
#else
    return new StudioMountHost(MountMessages, "page.messages", parent);
#endif
}

QWidget* createPortMount(QWidget* parent) {
#if ARP_STUDIO_HAS_COMMCFG
    return embedPage(parent, "page.ports", new commcfg::CommCfgPage(parent));
#else
    return new StudioMountHost(MountPorts, "page.ports", parent);
#endif
}

QWidget* createDatabaseMount(QWidget* parent) {
#if ARP_STUDIO_HAS_DBCFG
    return embedPage(parent, "page.database", new arp::dbcfg::DbcfgPage(parent));
#else
    return new StudioMountHost(MountDatabase, "page.database", parent);
#endif
}

QWidget* createDbMaintMount(QWidget* parent) {
#if ARP_STUDIO_HAS_DBMAINT
    return embedPage(parent, "page.dbmaint", new arp::dbmaint::DbMaintPage(parent));
#else
    return new StudioMountHost(MountDbMaint, "page.dbmaint", parent);
#endif
}

QWidget* createRealtimeMount(QWidget* parent) {
#if ARP_STUDIO_HAS_REALTIME
    return embedPage(parent, "page.realtime", new arp::realtime::RealtimePage(parent));
#else
    return new StudioMountHost(MountRealtime, "page.realtime", parent);
#endif
}
