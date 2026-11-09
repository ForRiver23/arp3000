#include "dbcfg_page.h"
#include "dbcfg_browse_widget.h"
#include "dbcfg_connection_widget.h"
#include "arp_dbcfg_styles.h"

#include <QLabel>
#include <QSplitter>
#include <QVBoxLayout>

namespace arp {
namespace dbcfg {

DbcfgPage::DbcfgPage(QWidget *parent)
    : QWidget(parent)
    , m_backend(0) {
    setObjectName(QStringLiteral("arpDbcfgRoot"));
    setStyleSheet(applicationStyleSheet());

    m_connection = new DbcfgConnectionWidget(this);
    m_browse = new DbcfgBrowseWidget(this);
    m_statusBar = new QLabel(this);
    m_statusBar->setProperty("class", QStringLiteral("arpDbcfgHint"));

    QSplitter *splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(m_connection);
    splitter->addWidget(m_browse);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->addWidget(splitter, 1);
    root->addWidget(m_statusBar);

    connect(m_connection, SIGNAL(statusMessage(QString)), this, SLOT(onStatusMessage(QString)));
    connect(m_browse, SIGNAL(statusMessage(QString)), this, SLOT(onStatusMessage(QString)));
    connect(m_connection, SIGNAL(connectionApplied()), this, SLOT(onConnectionApplied()));
}

DbcfgPage::~DbcfgPage()
{
    destroyBackend(m_backend);
    m_backend = 0;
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
    destroyBackend(m_backend);
    m_backend = createArpDbBackend(m_iniPath, m_libraryDir);
    m_connection->setBackend(m_backend);
    m_browse->setBackend(m_backend);
    m_connection->reloadFromBackend();
    m_browse->loadSchemaCatalog();
    onStatusMessage(tr("数据库配置页已就绪。"));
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

void DbcfgPage::onConnectionApplied()
{
    m_browse->refreshTable();
}

} // namespace dbcfg
} // namespace arp
