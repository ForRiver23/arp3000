#include "dbcfg_page.h"
#include "dbcfg_browse_widget.h"
#include "dbcfg_connection_widget.h"
#include "arp_dbcfg_styles.h"

#include <QFrame>
#include <QLabel>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QVBoxLayout>

namespace arp {
namespace dbcfg {

DbcfgPage::DbcfgPage(QWidget *parent)
    : QWidget(parent)
    , m_memory(0)
    , m_live(0)
    , m_connectionScroll(0) {
    setObjectName(QStringLiteral("arpDbcfgRoot"));
    setStyleSheet(applicationStyleSheet());
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    m_connection = new DbcfgConnectionWidget(this);
    m_connection->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);

    m_connectionScroll = new QScrollArea(this);
    m_connectionScroll->setObjectName(QStringLiteral("arpDbcfgConnectionScroll"));
    m_connectionScroll->setWidgetResizable(true);
    m_connectionScroll->setFrameShape(QFrame::NoFrame);
    m_connectionScroll->setAlignment(Qt::AlignTop);
    m_connectionScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_connectionScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_connectionScroll->setWidget(m_connection);
    m_connectionScroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    m_connectionScroll->setMinimumHeight(0);
    m_connectionScroll->setContentsMargins(0, 0, 0, 0);

    m_browse = new DbcfgBrowseWidget(this);
    m_browse->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_browse->setMinimumHeight(48);

    m_statusBar = new QLabel(this);
    m_statusBar->setProperty("class", QStringLiteral("arpDbcfgHint"));
    m_statusBar->setMargin(0);
    m_statusBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(m_connectionScroll, 0);
    root->addWidget(m_browse, 1);
    root->addWidget(m_statusBar, 0);
    tightenConnectionHeight();

    connect(m_connection, SIGNAL(statusMessage(QString)), this, SLOT(onStatusMessage(QString)));
    connect(m_browse, SIGNAL(statusMessage(QString)), this, SLOT(onStatusMessage(QString)));
    connect(m_connection, SIGNAL(connectionFinished(bool)), this, SLOT(onConnectionFinished(bool)));
}

DbcfgPage::~DbcfgPage()
{
    m_connection->shutdownProbe();
    m_browse->setBackend(0);
    if (!m_connection->probeRunning()) {
        destroyBackend(m_live);
        destroyBackend(m_memory);
    }
    m_live = 0;
    m_memory = 0;
}

void DbcfgPage::setIniPath(const QString &iniPath)
{
    m_iniPath = iniPath;
    m_connection->setIniPath(iniPath);
    rebuildBackend();
}

void DbcfgPage::setLibraryDir(const QString &libraryDir)
{
    m_libraryDir = libraryDir;
    rebuildBackend();
}

void DbcfgPage::rebuildBackend()
{
    m_connection->shutdownProbe();
    if (m_connection->probeRunning()) {
        onStatusMessage(tr("连接仍在进行，稍后再切换配置。"));
        return;
    }
    m_browse->setBackend(0);
    destroyBackend(m_live);
    destroyBackend(m_memory);
    m_live = 0;
    m_memory = createFakeBackend();
    m_memory->setLocation(m_iniPath, m_libraryDir);
    m_live = createLiveBackend(m_iniPath, m_libraryDir);
    if (m_live != 0) {
        m_live->setLocation(m_iniPath, m_libraryDir);
    }
    m_connection->setBackend(m_live != 0 ? m_live : m_memory);
    m_browse->setBackend(m_memory);
    m_connection->reloadFromBackend();
    m_browse->loadSchemaCatalog();
    onStatusMessage(tr("数据库配置页已就绪。浏览使用内存数据，连接成功后改为数据库。"));
}

DbcfgConnectionWidget *DbcfgPage::connectionWidget() const
{
    return m_connection;
}

DbcfgBrowseWidget *DbcfgPage::browseWidget() const
{
    return m_browse;
}

void DbcfgPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    tightenConnectionHeight();
}

void DbcfgPage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    tightenConnectionHeight();
}

void DbcfgPage::tightenConnectionHeight()
{
    if (m_connectionScroll == 0 || m_connection == 0 || m_connection->layout() == 0) {
        return;
    }
    const int contentHeight = m_connection->layout()->sizeHint().height();
    if (contentHeight <= 0 || m_connectionScroll->maximumHeight() == contentHeight) {
        return;
    }
    m_connectionScroll->setMaximumHeight(contentHeight);
}

void DbcfgPage::onStatusMessage(const QString &message)
{
    m_statusBar->setText(message);
}

void DbcfgPage::onConnectionFinished(bool useLiveDatabase)
{
    if (useLiveDatabase && m_live != 0) {
        m_browse->setBackend(m_live);
    } else {
        m_browse->setBackend(m_memory);
    }
    m_browse->refreshTable();
}

} // namespace dbcfg
} // namespace arp
