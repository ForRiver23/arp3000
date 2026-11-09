#include "dbcfg_connection_widget.h"
#include "dbcfg_connect_worker.h"
#include "dbcfg_connection_ini.h"

#include <QComboBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QThread>
#include <QVBoxLayout>

namespace arp {
namespace dbcfg {

DbcfgConnectionWidget::DbcfgConnectionWidget(QWidget *parent)
    : QWidget(parent)
    , m_backend(0)
    , m_cancelProbe(false)
    , m_probeThread(0)
    , m_probeWorker(0)
    , m_progress(0) {
    buildUi();
}

DbcfgConnectionWidget::~DbcfgConnectionWidget()
{
    shutdownProbe();
}

void DbcfgConnectionWidget::buildUi()
{
    QLabel *title = new QLabel(tr("数据库连接"), this);
    title->setProperty("class", QStringLiteral("arpDbcfgSectionTitle"));

    m_linkState = new QLabel(tr("连接状态：内存数据"), this);
    m_linkState->setProperty("class", QStringLiteral("arpDbcfgHint"));

    m_iniLabel = new QLabel(this);
    m_iniLabel->setProperty("class", QStringLiteral("arpDbcfgHint"));
    m_iniLabel->setWordWrap(true);

    m_driver = new QComboBox(this);
    m_driver->addItem(tr("MySQL 驱动"), QStringLiteral("mysql"));
    m_driver->addItem(tr("Oracle 驱动"), QStringLiteral("oracle"));
    m_driver->addItem(tr("达梦驱动"), QStringLiteral("dameng"));

    m_library = new QLineEdit(this);
    m_host = new QLineEdit(this);
    m_host->setPlaceholderText(tr("部署时填写"));
    m_port = new QSpinBox(this);
    m_port->setRange(0, 65535);
    m_port->setSpecialValueText(tr("不指定"));
    m_database = new QLineEdit(this);
    m_database->setPlaceholderText(tr("部署时填写"));
    m_user = new QLineEdit(this);
    m_user->setPlaceholderText(tr("部署时填写"));

    m_passwordHint = new QLabel(tr("口令不在此显示，也不写入配置文件，仅使用环境变量 %1")
                                    .arg(QLatin1String(passwordEnvName())),
                                this);
    m_passwordHint->setProperty("class", QStringLiteral("arpDbcfgHint"));
    m_passwordHint->setWordWrap(true);

    QLabel *libraryHint = new QLabel(tr("按该驱动库加载，失败不改用其他库。"), this);
    libraryHint->setProperty("class", QStringLiteral("arpDbcfgHint"));
    libraryHint->setWordWrap(true);

    QFormLayout *form = new QFormLayout();
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(4);
    form->setVerticalSpacing(1);
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->addRow(tr("驱动"), m_driver);
    form->addRow(tr("驱动库"), m_library);
    form->addRow(QString(), libraryHint);
    form->addRow(tr("主机"), m_host);
    form->addRow(tr("端口"), m_port);
    form->addRow(tr("数据库"), m_database);
    form->addRow(tr("用户"), m_user);
    form->addRow(QString(), m_passwordHint);

    m_saveButton = new QPushButton(tr("保存配置"), this);
    m_saveButton->setProperty("class", QStringLiteral("arpDbcfgPrimary"));
    m_testButton = new QPushButton(tr("测试连接"), this);

    QHBoxLayout *actions = new QHBoxLayout();
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(2);
    actions->addWidget(m_saveButton);
    actions->addWidget(m_testButton);
    actions->addStretch(1);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(1, 1, 1, 1);
    root->setSpacing(1);
    root->addWidget(title);
    root->addWidget(m_linkState);
    root->addWidget(m_iniLabel);
    root->addLayout(form);
    root->addLayout(actions);

    connect(m_driver, SIGNAL(currentIndexChanged(int)), this, SLOT(onDriverChanged(int)));
    connect(m_saveButton, SIGNAL(clicked()), this, SLOT(onSaveClicked()));
    connect(m_testButton, SIGNAL(clicked()), this, SLOT(onTestClicked()));

    onDriverChanged(m_driver->currentIndex());
    setLinkText(tr("连接状态：内存数据"));
}

void DbcfgConnectionWidget::setBackend(DbCfgBackend *backend)
{
    m_backend = backend;
}

void DbcfgConnectionWidget::setIniPath(const QString &iniPath)
{
    m_iniPath = iniPath;
    if (iniPath.isEmpty()) {
        m_iniLabel->setText(tr("未指定配置文件。"));
        return;
    }
    m_iniLabel->setText(tr("配置文件：%1").arg(iniPath));
}

QString DbcfgConnectionWidget::iniPath() const
{
    return m_iniPath;
}

bool DbcfgConnectionWidget::probeRunning() const
{
    return m_probeThread != 0 && m_probeThread->isRunning();
}

void DbcfgConnectionWidget::shutdownProbe()
{
    if (m_probeThread == 0) {
        return;
    }
    m_cancelProbe = true;
    m_probeThread->quit();
    m_probeThread->wait(5000);
    if (m_probeThread->isRunning()) {
        return;
    }
    m_probeThread = 0;
    m_probeWorker = 0;
}

DbConnectionFields DbcfgConnectionWidget::currentFields() const
{
    DbConnectionFields fields;
    fields.driver = m_driver->currentData().toString();
    fields.library = m_library->text().trimmed();
    fields.host = m_host->text().trimmed();
    fields.port = m_port->value();
    fields.database = m_database->text().trimmed();
    fields.user = m_user->text().trimmed();
    return fields;
}

void DbcfgConnectionWidget::applyFieldsToUi(const DbConnectionFields &fields)
{
    m_driver->blockSignals(true);
    const int driverIndex = m_driver->findData(fields.driver);
    if (driverIndex >= 0) {
        m_driver->setCurrentIndex(driverIndex);
    }
    m_driver->blockSignals(false);
    m_library->setText(fields.library);
    m_host->setText(fields.host);
    m_port->setValue(fields.port);
    m_database->setText(fields.database);
    m_user->setText(fields.user);
}

void DbcfgConnectionWidget::setLinkText(const QString &text)
{
    m_linkState->setText(text);
}

void DbcfgConnectionWidget::setBusy(bool busy)
{
    m_saveButton->setEnabled(!busy);
    m_testButton->setEnabled(!busy);
    m_driver->setEnabled(!busy);
}

void DbcfgConnectionWidget::reloadFromBackend()
{
    if (m_backend == 0) {
        return;
    }
    DbConnectionFields fields;
    QString error;
    const bool loaded = m_backend->loadConnectionFields(&fields, &error);
    if (!loaded) {
        applyFieldsToUi(defaultConnectionFields());
        setLinkText(tr("连接状态：内存数据"));
        if (!error.isEmpty()) {
            emit statusMessage(error);
        }
        return;
    }
    applyFieldsToUi(fields);
    setLinkText(tr("连接状态：内存数据"));
    if (m_iniPath.isEmpty() || !QFileInfo::exists(m_iniPath)) {
        emit statusMessage(tr("配置文件不存在，已填入空连接。浏览使用内存数据。"));
        return;
    }
    emit statusMessage(tr("已加载连接配置。浏览使用内存数据，直到连接成功。"));
}

void DbcfgConnectionWidget::onDriverChanged(int index)
{
    Q_UNUSED(index);
    const QString driver = m_driver->currentData().toString();
    m_library->setText(defaultLibraryForDriver(driver));
}

void DbcfgConnectionWidget::onSaveClicked()
{
    if (m_backend == 0) {
        showError(tr("数据库后端未就绪。"));
        return;
    }
    if (probeRunning()) {
        return;
    }
    QString error;
    if (!validateConnectionFields(currentFields(), &error)) {
        showError(error.isEmpty() ? tr("连接项无效。") : error);
        return;
    }
    if (!m_backend->saveConnectionFields(currentFields(), &error)) {
        showError(error.isEmpty() ? tr("保存失败。") : error);
        return;
    }
    emit statusMessage(tr("配置已保存。口令仍只使用环境变量 %1。").arg(QLatin1String(passwordEnvName())));
}

void DbcfgConnectionWidget::onTestClicked()
{
    if (m_backend == 0) {
        showError(tr("数据库后端未就绪。"));
        return;
    }
    if (probeRunning()) {
        return;
    }
    QString error;
    const DbConnectionFields fields = currentFields();
    if (!validateConnectionFields(fields, &error)) {
        showError(error.isEmpty() ? tr("连接项无效。") : error);
        return;
    }
    if (!m_backend->saveConnectionFields(fields, &error)) {
        showError(error.isEmpty() ? tr("保存失败。") : error);
        return;
    }

    m_cancelProbe = false;
    setBusy(true);
    setLinkText(tr("连接状态：正在连接"));

    m_progress = new QProgressDialog(tr("正在连接数据库…"), tr("取消"), 0, 100, this);
    m_progress->setWindowModality(Qt::WindowModal);
    m_progress->setMinimumDuration(0);
    m_progress->setValue(10);
    connect(m_progress, SIGNAL(canceled()), this, SLOT(onProbeCanceled()));

    m_probeThread = new QThread();
    m_probeWorker = new DbcfgConnectWorker();
    m_probeWorker->setBackend(m_backend);
    m_probeWorker->moveToThread(m_probeThread);
    connect(m_probeThread, SIGNAL(started()), m_probeWorker, SLOT(run()));
    connect(m_probeWorker, SIGNAL(progressChanged(int,QString)),
            this, SLOT(onProbeProgress(int,QString)));
    connect(m_probeWorker, SIGNAL(finished(bool,QString)),
            this, SLOT(onProbeFinished(bool,QString)));
    connect(m_probeWorker, SIGNAL(finished(bool,QString)),
            m_probeThread, SLOT(quit()), Qt::DirectConnection);
    connect(m_probeThread, SIGNAL(finished()), m_probeWorker, SLOT(deleteLater()));
    connect(m_probeThread, SIGNAL(finished()), m_probeThread, SLOT(deleteLater()));
    m_probeThread->start();
}

void DbcfgConnectionWidget::onProbeCanceled()
{
    m_cancelProbe = true;
}

void DbcfgConnectionWidget::onProbeProgress(int percent, const QString &message)
{
    if (m_progress != 0) {
        m_progress->setValue(percent);
        m_progress->setLabelText(message);
    }
}

void DbcfgConnectionWidget::onProbeFinished(bool success, const QString &message)
{
    const bool canceled = m_cancelProbe;
    if (m_progress != 0) {
        disconnect(m_progress, SIGNAL(canceled()), this, SLOT(onProbeCanceled()));
        m_progress->setValue(100);
        m_progress->close();
        m_progress->deleteLater();
        m_progress = 0;
    }
    m_probeThread = 0;
    m_probeWorker = 0;
    setBusy(false);

    if (canceled) {
        setLinkText(tr("连接状态：内存数据"));
        emit statusMessage(tr("连接已取消。浏览仍使用内存数据。"));
        emit connectionFinished(false);
        return;
    }
    if (success && m_backend != 0 && m_backend->isLiveDatabase()) {
        setLinkText(tr("连接状态：已连接"));
        emit statusMessage(tr("连接成功。"));
        emit connectionFinished(true);
        return;
    }
    setLinkText(tr("连接状态：内存数据"));
    QString text = message;
    if (!text.contains(tr("内存数据"))) {
        text = tr("%1 未改用其他驱动库。浏览仍使用内存数据。").arg(message);
    }
    showError(text);
    emit connectionFinished(false);
}

void DbcfgConnectionWidget::showError(const QString &message)
{
    QMessageBox::warning(this, tr("数据库配置"), message);
}

} // namespace dbcfg
} // namespace arp
