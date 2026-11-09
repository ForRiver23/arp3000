#include "database_page.h"

#include "studio_style.h"
#include "textutil.h"

#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QVBoxLayout>

namespace {

QString libraryForDriver(const QString& driver) {
    if (driver == QLatin1String("mysql")) {
        return QString::fromLatin1("libmysqlclient");
    }
    if (driver == QLatin1String("oracle")) {
        return QString::fromLatin1("libclntsh");
    }
    if (driver == QLatin1String("dameng")) {
        return QString::fromLatin1("libdmdpi");
    }
    return QString();
}

bool allowedDriver(const QString& driver) {
    return driver == QLatin1String("mysql")
        || driver == QLatin1String("oracle")
        || driver == QLatin1String("dameng");
}

bool cleanField(const QString& text) {
    return !text.contains(QLatin1Char('\n')) && !text.contains(QLatin1Char('\r'));
}

bool portAllowed(const QString& port) {
    if (port.isEmpty()) {
        return true;
    }
    bool ok = false;
    const int value = port.toInt(&ok);
    return ok && value >= 1 && value <= 65535;
}

void wipe(QString* text) {
    if (text == nullptr) {
        return;
    }
    text->fill(QLatin1Char(' '));
    text->clear();
}

}  // namespace

bool saveDbConfigFile(const DbSettings& settings, const QString& path, QString* error) {
    if (!allowedDriver(settings.driver)) {
        if (error != nullptr) {
            *error = zh("类型只能是 mysql、oracle 或 dameng");
        }
        return false;
    }
    if (!portAllowed(settings.port)) {
        if (error != nullptr) {
            *error = zh("port 需要为空或 1 到 65535 的整数");
        }
        return false;
    }
    const QString fields[] = {
        settings.driver, settings.library, settings.host,
        settings.port, settings.databaseName, settings.user
    };
    for (int i = 0; i < 6; ++i) {
        if (!cleanField(fields[i])) {
            if (error != nullptr) {
                *error = zh("字段不能包含换行");
            }
            return false;
        }
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error != nullptr) {
            *error = zh("无法写入配置文件");
        }
        return false;
    }
    QByteArray body;
    body += "driver=" + settings.driver.toUtf8() + "\n";
    body += "library=" + settings.library.toUtf8() + "\n";
    body += "host=" + settings.host.toUtf8() + "\n";
    body += "port=" + settings.port.toUtf8() + "\n";
    body += "database=" + settings.databaseName.toUtf8() + "\n";
    body += "user=" + settings.user.toUtf8() + "\n";
    body += "password=ARP_DB_PASSWORD\n";
    if (file.write(body) != body.size()) {
        if (error != nullptr) {
            *error = zh("无法写入配置文件");
        }
        return false;
    }
    return true;
}

bool loadDbConfigFile(const QString& path, DbSettings* settings, QString* message) {
    if (settings == nullptr) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (message != nullptr) {
            *message = zh("无法读取配置文件");
        }
        return false;
    }
    DbSettings loaded;
    bool ignored = false;
    while (!file.atEnd()) {
        QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        const int split = line.indexOf(QLatin1Char('='));
        if (split <= 0) {
            continue;
        }
        const QString key = line.left(split).trimmed();
        QString value = line.mid(split + 1).trimmed();
        if (key == QLatin1String("password") || key == QLatin1String("password_env")
            || key == QLatin1String("passwd")) {
            if (value != QLatin1String("ARP_DB_PASSWORD")) {
                ignored = true;
            }
            wipe(&value);
            continue;
        }
        if (key == QLatin1String("driver")) {
            loaded.driver = value;
        } else if (key == QLatin1String("library")) {
            loaded.library = value;
        } else if (key == QLatin1String("host")) {
            loaded.host = value;
        } else if (key == QLatin1String("port")) {
            loaded.port = value;
        } else if (key == QLatin1String("database")) {
            loaded.databaseName = value;
        } else if (key == QLatin1String("user")) {
            loaded.user = value;
        }
    }
    *settings = loaded;
    if (message != nullptr) {
        if (ignored) {
            *message = zh("已忽略配置文件中的口令，只保留环境变量名 ARP_DB_PASSWORD");
        } else {
            *message = zh("已加载连接配置");
        }
    }
    return true;
}

DatabasePage::DatabasePage(StudioStore* store, QWidget* parent)
    : QWidget(parent),
      m_store(store),
      m_driver(nullptr),
      m_library(nullptr),
      m_host(nullptr),
      m_port(nullptr),
      m_database(nullptr),
      m_user(nullptr),
      m_envState(nullptr),
      m_save(nullptr),
      m_load(nullptr),
      m_writable(false) {
    setObjectName(QString::fromLatin1("page.database"));
    QLabel* hint = new QLabel(
        zh("选择 mysql、oracle 或 dameng，填写 library、host、port、database、user。口令不写入配置文件。"),
        this);
    hint->setWordWrap(true);

    m_driver = new QComboBox(this);
    m_driver->setObjectName(QString::fromLatin1("db.driver"));
    m_driver->addItem(QString::fromLatin1("mysql"));
    m_driver->addItem(QString::fromLatin1("oracle"));
    m_driver->addItem(QString::fromLatin1("dameng"));
    m_library = new QLineEdit(this);
    m_library->setObjectName(QString::fromLatin1("db.library"));
    m_host = new QLineEdit(this);
    m_host->setObjectName(QString::fromLatin1("db.host"));
    m_port = new QLineEdit(this);
    m_port->setObjectName(QString::fromLatin1("db.port"));
    m_database = new QLineEdit(this);
    m_database->setObjectName(QString::fromLatin1("db.database"));
    m_user = new QLineEdit(this);
    m_user->setObjectName(QString::fromLatin1("db.user"));
    QLabel* envName = new QLabel(QString::fromLatin1("ARP_DB_PASSWORD"), this);
    envName->setObjectName(QString::fromLatin1("db.passwordEnv"));
    m_envState = new QLabel(this);
    m_envState->setObjectName(QString::fromLatin1("db.envState"));

    QFormLayout* form = new QFormLayout;
    StudioStyle::polish(form);
    form->addRow(zh("类型"), m_driver);
    form->addRow(QString::fromLatin1("library"), m_library);
    form->addRow(QString::fromLatin1("host"), m_host);
    form->addRow(QString::fromLatin1("port"), m_port);
    form->addRow(QString::fromLatin1("database"), m_database);
    form->addRow(QString::fromLatin1("user"), m_user);
    form->addRow(zh("口令环境变量"), envName);
    form->addRow(zh("环境变量"), m_envState);

    m_save = new QPushButton(zh("保存配置"), this);
    m_save->setObjectName(QString::fromLatin1("db.save"));
    m_load = new QPushButton(zh("加载配置"), this);
    m_load->setObjectName(QString::fromLatin1("db.load"));
    connect(m_save, SIGNAL(clicked(bool)), this, SLOT(onSave()));
    connect(m_load, SIGNAL(clicked(bool)), this, SLOT(onLoad()));
    setWritable(false);
    connect(m_driver, SIGNAL(currentIndexChanged(int)), this, SLOT(onDriver(int)));

    QHBoxLayout* buttons = new QHBoxLayout;
    StudioStyle::polish(buttons);
    buttons->addWidget(m_save);
    buttons->addWidget(m_load);
    buttons->addStretch(1);

    QVBoxLayout* root = new QVBoxLayout(this);
    StudioStyle::polish(root);
    root->addWidget(hint);
    root->addLayout(form);
    root->addLayout(buttons);
    root->addStretch(1);

    showSettings(store->dbSettings());
    refreshEnv();
}

DbSettings DatabasePage::settingsFromForm() const {
    DbSettings settings;
    settings.driver = m_driver->currentText();
    settings.library = m_library->text().trimmed();
    settings.host = m_host->text().trimmed();
    settings.port = m_port->text().trimmed();
    settings.databaseName = m_database->text().trimmed();
    settings.user = m_user->text().trimmed();
    return settings;
}

void DatabasePage::showSettings(const DbSettings& settings) {
    m_driver->blockSignals(true);
    const int index = m_driver->findText(settings.driver);
    if (index >= 0) {
        m_driver->setCurrentIndex(index);
    }
    m_driver->blockSignals(false);
    m_library->setText(settings.library);
    m_host->setText(settings.host);
    m_port->setText(settings.port);
    m_database->setText(settings.databaseName);
    m_user->setText(settings.user);
}

bool DatabasePage::saveFile(const QString& path, QString* error) {
    const DbSettings settings = settingsFromForm();
    if (!saveDbConfigFile(settings, path, error)) {
        return false;
    }
    m_store->setDbSettings(settings);
    return true;
}

bool DatabasePage::loadFile(const QString& path, QString* message) {
    DbSettings settings;
    if (!loadDbConfigFile(path, &settings, message)) {
        return false;
    }
    showSettings(settings);
    m_store->setDbSettings(settingsFromForm());
    return true;
}

void DatabasePage::setWritable(bool writable) {
    m_writable = writable;
    if (m_save != nullptr) {
        m_save->setEnabled(writable);
    }
    if (m_load != nullptr) {
        m_load->setEnabled(writable);
    }
}

void DatabasePage::refreshEnv() {
    QByteArray raw = qgetenv("ARP_DB_PASSWORD");
    const bool present = !raw.isEmpty();
    raw.fill('\0');
    raw.clear();
    m_envState->setText(present ? zh("已设置") : zh("未设置"));
}

void DatabasePage::onDriver(int index) {
    Q_UNUSED(index);
    m_library->setText(libraryForDriver(m_driver->currentText()));
}

void DatabasePage::onSave() {
    if (!m_writable) {
        return;
    }
    const QString path = QFileDialog::getSaveFileName(
        this, zh("保存数据库连接配置"),
        QString::fromLatin1("arp-studio-db.ini"),
        zh("配置文件 (*.ini)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!saveFile(path, &error)) {
        QMessageBox box(this);
        box.setWindowTitle(zh("无法保存"));
        box.setText(error);
        box.addButton(zh("确定"), QMessageBox::AcceptRole);
        box.exec();
    }
}

void DatabasePage::onLoad() {
    if (!m_writable) {
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, zh("加载数据库连接配置"),
        QString(),
        zh("配置文件 (*.ini)"));
    if (path.isEmpty()) {
        return;
    }
    QString message;
    QMessageBox box(this);
    box.setWindowTitle(zh("加载配置"));
    if (!loadFile(path, &message)) {
        box.setText(message);
    } else {
        box.setText(message);
    }
    box.addButton(zh("确定"), QMessageBox::AcceptRole);
    box.exec();
}

void DatabasePage::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    refreshEnv();
}
