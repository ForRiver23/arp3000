#include "studio_mount.h"

#include "studio_external.h"
#include "studio_style.h"
#include "studio_ui.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"

#include <QEvent>
#include <QLabel>
#include <QPalette>
#include <QVBoxLayout>

#if ARP_STUDIO_HAS_PROTO_PAGE
#include "arp/proto_page/proto_monitor_page.h"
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

namespace arp {
namespace studio {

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
        m_heading->setFont(arp::ui::Metrics::font(arp::ui::Metrics::titlePointSize(), true));
        m_body = new QLabel(this);
        m_body->setWordWrap(true);
        QPalette bodyPalette = m_body->palette();
        bodyPalette.setColor(QPalette::WindowText, arp::ui::Palette::muted());
        m_body->setPalette(bodyPalette);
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
            m_heading->setText(StudioUi::tr("报文监视"));
            m_body->setText(StudioUi::tr("报文监视由外部页面提供。本壳不实现报文监视。"));
        } else if (m_kind == MountPorts) {
            m_heading->setText(StudioUi::tr("前置端口"));
            m_body->setText(StudioUi::tr("前置端口由外部页面提供。本壳不实现前置端口页。"));
        } else if (m_kind == MountDatabase) {
            m_heading->setText(StudioUi::tr("数据库"));
            m_body->setText(StudioUi::tr("连库由外部页面提供。本壳不实现数据库页。"));
        } else if (m_kind == MountDbMaint) {
            m_heading->setText(StudioUi::tr("数据库维护"));
            m_body->setText(StudioUi::tr("数据库维护由外部页面提供。本壳不实现导入、导出、升级、备份或清理。"));
        } else {
            m_heading->setText(StudioUi::tr("实时数据"));
            m_body->setText(StudioUi::tr("实时数据由外部页面提供。本壳不实现六个页签。"));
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
    return embedPage(parent, "page.ports", new arp::commcfg::CommCfgPage(parent));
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

}  // namespace studio
}  // namespace arp

