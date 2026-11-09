#include "dbcfg_page.h"
#include "dbcfg_browse_widget.h"
#include "dbcfg_connection_widget.h"
#include "arp_dbcfg_styles.h"

#include <QFrame>
#include <QLabel>
#include <QScrollArea>
#include <QSplitter>
#include <QVBoxLayout>

namespace arp {
namespace dbcfg {

DbcfgPage::DbcfgPage(QWidget *parent)
    : QWidget(parent)
    , m_memory(0)
    , m_live(0) {
    setObjectName(QStringLiteral("arpDbcfgRoot"));
    setStyleSheet(applicationStyleSheet());
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    m_connection = new DbcfgConnectionWidget(this);
    m_connection->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);

    QScrollArea *connectionScroll = new QScrollArea(this);
    connectionScroll->setWidgetResizable(true);
    connectionScroll->setFrameShape(QFrame::NoFrame);
    connectionScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    connectionScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    connectionScroll->setWidget(m_connection);
    connectionScroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    connectionScroll->setMinimumHeight(48);

    m_browse = new DbcfgBrowseWidget(this);
    m_browse->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_browse->setMinimumHeight(48);

    m_statusBar = new QLabel(this);
    m_statusBar->setProperty("class", QStringLiteral("arpDbcfgHint"));
    m_statusBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QSplitter *splitter = new QSplitter(Qt::Vertical, this);
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(4);
    splitter->addWidget(connectionScroll);
    splitter->addWidget(m_browse);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes(QList<int>() << m_connection->sizeHint().height() << 10000);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(2, 2, 2, 2);
    root->setSpacing(2);
    root->addWidget(splitter, 1);
    root->addWidget(m_statusBar);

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
