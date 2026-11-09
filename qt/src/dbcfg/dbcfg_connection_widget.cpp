#include "dbcfg_connection_widget.h"

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace arp {
namespace dbcfg {

namespace {

const char kPasswordEnvName[] = "ARP_DB_PASSWORD";

} // namespace

DbcfgConnectionWidget::DbcfgConnectionWidget(QWidget *parent)
    : QWidget(parent)
    , m_backend(0) {
    buildUi();
}

void DbcfgConnectionWidget::buildUi()
{
    QLabel *title = new QLabel(tr("数据库连接"), this);
    title->setProperty("class", QStringLiteral("arpDbcfgSectionTitle"));

    m_driver = new QComboBox(this);
    m_driver->addItem(tr("MySQL 驱动"), QStringLiteral("mysql"));
    m_driver->addItem(tr("Oracle 驱动"), QStringLiteral("oracle"));
    m_driver->addItem(tr("达梦驱动"), QStringLiteral("dameng"));

    m_library = new QLineEdit(this);
    m_host = new QLineEdit(this);
    m_port = new QSpinBox(this);
    m_port->setRange(0, 65535);
    m_database = new QLineEdit(this);
    m_user = new QLineEdit(this);

    m_passwordHint = new QLabel(tr("口令不在此显示，也不写入配置文件，仅使用环境变量 %1")
                                    .arg(QLatin1String(kPasswordEnvName)),
                                this);
    m_passwordHint->setProperty("class", QStringLiteral("arpDbcfgHint"));
    m_passwordHint->setWordWrap(true);

    QFormLayout *form = new QFormLayout();
    form->addRow(tr("驱动"), m_driver);
    form->addRow(tr("驱动库"), m_library);
    form->addRow(tr("主机"), m_host);
    form->addRow(tr("端口"), m_port);
    form->addRow(tr("数据库"), m_database);
    form->addRow(tr("用户"), m_user);
    form->addRow(QString(), m_passwordHint);

    m_saveButton = new QPushButton(tr("保存配置"), this);
    m_saveButton->setProperty("class", QStringLiteral("arpDbcfgPrimary"));
    m_testButton = new QPushButton(tr("测试连接"), this);

    QHBoxLayout *actions = new QHBoxLayout();
    actions->addWidget(m_saveButton);
    actions->addWidget(m_testButton);
    actions->addStretch(1);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->addWidget(title);
    root->addLayout(form);
    root->addLayout(actions);
    root->addStretch(1);

    connect(m_driver, SIGNAL(currentIndexChanged(int)), this, SLOT(onDriverChanged(int)));
    connect(m_saveButton, SIGNAL(clicked()), this, SLOT(onSaveClicked()));
    connect(m_testButton, SIGNAL(clicked()), this, SLOT(onTestClicked()));

    onDriverChanged(m_driver->currentIndex());
}

void DbcfgConnectionWidget::setBackend(DbCfgBackend *backend)
{
    m_backend = backend;
}

void DbcfgConnectionWidget::setIniPath(const QString &iniPath)
{
    m_iniPath = iniPath;
}

QString DbcfgConnectionWidget::iniPath() const
{
    return m_iniPath;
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
    const int driverIndex = m_driver->findData(fields.driver);
    if (driverIndex >= 0) {
        m_driver->setCurrentIndex(driverIndex);
    }
    m_library->setText(fields.library);
    m_host->setText(fields.host);
    m_port->setValue(fields.port);
    m_database->setText(fields.database);
    m_user->setText(fields.user);
}

void DbcfgConnectionWidget::reloadFromBackend()
{
    if (m_backend == 0) {
        return;
    }
    DbConnectionFields fields;
    QString error;
    if (m_backend->loadConnectionFields(&fields, &error)) {
        applyFieldsToUi(fields);
        emit statusMessage(tr("已加载连接配置。"));
    } else if (!error.isEmpty()) {
        emit statusMessage(error);
    }
}

void DbcfgConnectionWidget::onDriverChanged(int index)
{
    Q_UNUSED(index);
    const QString driver = m_driver->currentData().toString();
    if (driver == QLatin1String("oracle")) {
        m_library->setText(QStringLiteral("arp_db_oracle"));
    } else if (driver == QLatin1String("dameng")) {
        m_library->setText(QStringLiteral("arp_db_dameng"));
    } else {
        m_library->setText(QStringLiteral("arp_db_mysql"));
    }
}

void DbcfgConnectionWidget::onSaveClicked()
{
    if (m_backend == 0) {
        showError(tr("数据库后端未就绪。"));
        return;
    }
    QString error;
    if (!m_backend->saveConnectionFields(currentFields(), &error)) {
        showError(error.isEmpty() ? tr("保存失败。") : error);
        return;
    }
    emit statusMessage(tr("配置已保存。"));
    emit connectionApplied();
}

void DbcfgConnectionWidget::onTestClicked()
{
    if (m_backend == 0) {
        showError(tr("数据库后端未就绪。"));
        return;
    }
    QString error;
    if (m_backend->saveConnectionFields(currentFields(), &error)) {
        error.clear();
    }
    if (!m_backend->testConnection(&error)) {
        showError(error.isEmpty() ? tr("连接失败。") : error);
        return;
    }
    emit statusMessage(tr("连接成功。"));
    emit connectionApplied();
}

void DbcfgConnectionWidget::showError(const QString &message)
{
    QMessageBox::warning(this, tr("数据库配置"), message);
}

} // namespace dbcfg
} // namespace arp
