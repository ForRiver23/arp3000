#include "maintenance_section.h"

#include "arp/db/database.h"
#include "arp/studio/config_page.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/record_page.h"
#include "arp/studio/studio_app.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"
#include "studio_ui.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace arp {
namespace studio {

namespace {

QString moduleName() {
    return StudioUi::tr("系统维护");
}

/* 口令只从这个环境变量读（AGENTS.md）。连接配置文件里只写变量名。 */
const char kPasswordEnv[] = "ARP_DB_PASSWORD";

/* 数据库维护页的六项：节点文字和交给页的 focusObject 的键
 * （arp_dbmaint 的 MaintPage 认这几个键）。 */
const struct {
    const char *text;
    const char *objectKey;
} kDbMaintItems[] = {
    {QT_TRANSLATE_NOOP("StudioUi", "配置库导入"), "import"},
    {QT_TRANSLATE_NOOP("StudioUi", "配置库导出"), "export"},
    {QT_TRANSLATE_NOOP("StudioUi", "版本升级"), "upgrade"},
    {QT_TRANSLATE_NOOP("StudioUi", "备份恢复"), "backup"},
    {QT_TRANSLATE_NOOP("StudioUi", "历史清理"), "cleanup"},
    {QT_TRANSLATE_NOOP("StudioUi", "历史记录"), "history"},
};

class MaintenanceNavigator : public NavigatorTree {
public:
    MaintenanceNavigator(const StudioRegistry *registry, StudioContext *context, QWidget *parent)
        : NavigatorTree(context, parent) {
        setObjectName(QStringLiteral("nav.maintenance"));
        searchBox()->hide();
        const struct {
            QString text;
            const char *key;
        } items[] = {
            {StudioUi::tr("用户与权限"), "maint.users"},
            {StudioUi::tr("数据库维护"), "maint.dbmaint"},
            {StudioUi::tr("连接配置"), "maint.connection"},
        };
        for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); ++i) {
            const QString key = QLatin1String(items[i].key);
            if (!registry->canCreate(key)) {
                continue;
            }
            QTreeWidgetItem *node = addNode(nullptr, items[i].text, key);
            if (key != QLatin1String("maint.dbmaint")) {
                continue;
            }
            // 数据库维护的六项挂在下面：打开同一页并切到那一项，页里不再另有一列导航。
            for (size_t k = 0; k < sizeof(kDbMaintItems) / sizeof(kDbMaintItems[0]); ++k) {
                const QString objectKey = QLatin1String(kDbMaintItems[k].objectKey);
                addNode(node, StudioUi::tr(kDbMaintItems[k].text), key,
                        key + QLatin1Char('/') + objectKey, objectKey);
            }
            node->setExpanded(true);
        }
    }
};

/* 库类型：ini 的 driver、驱动库名、界面上的名字（qt/src/operate/db/README.md）。 */
const struct {
    const char *driver;
    const char *library;
    const char *title;
} kDrivers[] = {
    {"mysql", "arp_db_mysql", QT_TRANSLATE_NOOP("StudioUi", "MySQL")},
    {"oracle", "arp_db_oracle", QT_TRANSLATE_NOOP("StudioUi", "Oracle")},
    {"dameng", "arp_db_dameng", QT_TRANSLATE_NOOP("StudioUi", "达梦")},
    {"sqlite", "arp_db_sqlite", QT_TRANSLATE_NOOP("StudioUi", "SQLite 本机库文件")},
};

QString driverTitle(const QString &driver) {
    for (size_t i = 0; i < sizeof(kDrivers) / sizeof(kDrivers[0]); ++i) {
        if (driver.compare(QLatin1String(kDrivers[i].driver), Qt::CaseInsensitive) == 0) {
            return StudioUi::tr(kDrivers[i].title);
        }
    }
    return driver;
}

/* 库名一栏的叫法随库类型：Oracle 填服务名，SQLite 填库文件。 */
QString nameCaption(const QString &driver) {
    if (driver == QLatin1String("oracle")) {
        return StudioUi::tr("服务名");
    }
    if (driver == QLatin1String("sqlite")) {
        return StudioUi::tr("库文件");
    }
    return StudioUi::tr("数据库名");
}

QLabel *sectionTitle(const QString &text, QWidget *parent) {
    QLabel *label = new QLabel(text, parent);
    arp::ui::TextRoles::apply(label, arp::ui::TextRole::Title);
    return label;
}

/*
 * 表单：标签一列、输入一列，标签左对齐，和输入隔三个间距，行距两个间距。用网格而不用 QFormLayout：
 * Qt 5 的 QFormLayout 里藏起来的行还占着行距，按库类型藏掉主机、端口、账号时会留下一截空当；
 * 网格里整行都藏起来就不占地方。
 */
QGridLayout *makeForm() {
    const int gap = arp::ui::Metrics::gap();
    QGridLayout *form = new QGridLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(gap * 3);
    form->setVerticalSpacing(gap * 2);
    form->setColumnStretch(1, 1);
    return form;
}

/* 加一行。grow 为假的输入（下拉框、数字框）按自己的宽，不拉满一栏。 */
void addRow(QGridLayout *form, QWidget *caption, QWidget *field, bool grow) {
    const int row = form->rowCount();
    form->addWidget(caption, row, 0, Qt::AlignLeft | Qt::AlignVCenter);
    form->addWidget(field, row, 1, grow ? Qt::Alignment() : Qt::AlignLeft | Qt::AlignVCenter);
}

QLabel *readOnlyValue(QWidget *parent) {
    QLabel *label = new QLabel(parent);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

/*
 * 表单放进限宽的一栏（约 40 个汉字）：大屏上输入框不拉满整页。不给对齐，布局按栏宽上限
 * 和页宽取小的、靠左放（给了对齐就只按 sizeHint 的宽）。栏里不放自动换行的文字：布局按整页宽
 * 替它算换行后的高，
 * 栏比页窄时会少算几行；说明和结果放在栏外，按页宽换行。
 */
QWidget *formColumn(QLayout *form, QWidget *parent) {
    QWidget *column = new QWidget(parent);
    column->setLayout(form);
    column->setMaximumWidth(parent->fontMetrics().horizontalAdvance(QString(40, QChar(0x4e2d))));
    return column;
}

/*
 * 连接配置：上面是当前连接（库类型、主机、端口、库名、账号），下面填另一个库的这几项，可以测试连接、
 * 切换过去，也可以从连接配置文件（ini）读入、另存成文件给启动器的 --db-config 用（用户 2026-11-26
 * 「连接配置界面是否考虑数据库名称与数据库账号」）。口令只从环境变量 ARP_DB_PASSWORD 读，这一页
 * 不收口令，文件里也只写变量名；页上只说本机有没有设这个变量。
 */
class ConnectionPage : public ConfigPage {
public:
    ConnectionPage(const QString &key, StudioContext *context, QWidget *parent)
        : ConfigPage(parent),
          m_key(key),
          m_context(context),
          m_state(new QLabel(this)),
          m_nowKind(readOnlyValue(this)),
          m_nowHost(readOnlyValue(this)),
          m_nowPort(readOnlyValue(this)),
          m_nowName(readOnlyValue(this)),
          m_nowUser(readOnlyValue(this)),
          m_kind(new QComboBox(this)),
          m_host(new QLineEdit(this)),
          m_port(new QSpinBox(this)),
          m_name(new QLineEdit(this)),
          m_user(new QLineEdit(this)),
          m_password(new QLabel(this)),
          m_readonlyHint(nullptr),
          m_result(new QLabel(this)) {
        setObjectName(QStringLiteral("page.maint.connection"));
        const int gap = arp::ui::Metrics::gap();
        for (size_t i = 0; i < sizeof(kDrivers) / sizeof(kDrivers[0]); ++i) {
            m_kind->addItem(StudioUi::tr(kDrivers[i].title), QLatin1String(kDrivers[i].driver));
        }
        m_kind->setObjectName(QStringLiteral("connection.kind"));
        m_host->setObjectName(QStringLiteral("connection.host"));
        m_host->setPlaceholderText(StudioUi::tr("主机名或地址，留空为本机"));
        m_port->setObjectName(QStringLiteral("connection.port"));
        m_port->setRange(0, 65535);
        m_port->setSpecialValueText(StudioUi::tr("缺省"));
        m_name->setObjectName(QStringLiteral("connection.database"));
        m_user->setObjectName(QStringLiteral("connection.user"));
        m_user->setPlaceholderText(StudioUi::tr("登录数据库的账号"));

        // 当前连接：只读。没接库时只有一行状态，下面几行藏起来。
        QGridLayout *now = makeForm();
        addRow(now, new QLabel(StudioUi::tr("状态"), this), m_state, false);
        m_nowNameCaption = new QLabel(StudioUi::tr("数据库名"), this);
        const QString captions[] = {StudioUi::tr("库类型"), StudioUi::tr("主机"),
                                    StudioUi::tr("端口"), QString(), StudioUi::tr("账号")};
        QLabel *values[] = {m_nowKind, m_nowHost, m_nowPort, m_nowName, m_nowUser};
        for (int i = 0; i < 5; ++i) {
            QLabel *caption =
                captions[i].isEmpty() ? m_nowNameCaption : new QLabel(captions[i], this);
            addRow(now, caption, values[i], true);
            m_nowRows << caption << values[i];
        }

        // 另一个库：库名一栏在 SQLite 时带「浏览」选库文件。
        m_pickFile = new QPushButton(StudioUi::tr("浏览…"), this);
        QWidget *nameField = new QWidget(this);
        QHBoxLayout *nameRow = new QHBoxLayout(nameField);
        nameRow->setContentsMargins(0, 0, 0, 0);
        nameRow->setSpacing(gap * 2);
        nameRow->addWidget(m_name, 1);
        nameRow->addWidget(m_pickFile);
        m_hostCaption = new QLabel(StudioUi::tr("主机"), this);
        m_portCaption = new QLabel(StudioUi::tr("端口"), this);
        m_nameCaption = new QLabel(StudioUi::tr("数据库名"), this);
        m_userCaption = new QLabel(StudioUi::tr("账号"), this);
        QGridLayout *other = makeForm();
        addRow(other, new QLabel(StudioUi::tr("库类型"), this), m_kind, false);
        addRow(other, m_hostCaption, m_host, true);
        addRow(other, m_portCaption, m_port, false);
        addRow(other, m_nameCaption, nameField, true);
        addRow(other, m_userCaption, m_user, true);
        addRow(other, new QLabel(StudioUi::tr("口令"), this), m_password, false);

        QPushButton *load = new QPushButton(StudioUi::tr("从文件读入…"), this);
        QPushButton *saveAs = new QPushButton(StudioUi::tr("另存为文件…"), this);
        QPushButton *test = new QPushButton(StudioUi::tr("测试连接"), this);
        m_switch = new arp::ui::CommandButton(StudioUi::tr("切换到这个库"),
                                              arp::ui::CommandRole::Primary, this);
        load->setObjectName(QStringLiteral("connection.load"));
        saveAs->setObjectName(QStringLiteral("connection.saveAs"));
        test->setObjectName(QStringLiteral("connection.test"));
        m_switch->setObjectName(QStringLiteral("connection.switch"));
        QHBoxLayout *buttons = new QHBoxLayout;
        buttons->setSpacing(gap * 2);
        buttons->addWidget(test);
        buttons->addWidget(m_switch);
        buttons->addSpacing(gap * 4);
        buttons->addWidget(load);
        buttons->addWidget(saveAs);
        buttons->addStretch(1);

        QLabel *hint = new QLabel(
            StudioUi::tr("填库类型、主机、库名和账号，先测试连接，再切换。切换时先关掉其余的页，"
                         "未保存的修改逐页询问。口令不在这里填，另存的文件里也只写环境变量名，"
                         "可以给启动器的「--db-config」用。"),
            this);
        hint->setWordWrap(true);
        arp::ui::TextRoles::apply(hint, arp::ui::TextRole::Hint);
        m_result->setWordWrap(true);
        m_result->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_readonlyHint = new QLabel(StudioUi::tr("只读：登录维护用户后才能切换配置库。"), this);
        m_readonlyHint->setObjectName(QStringLiteral("conn.readonlyHint"));
        m_readonlyHint->setWordWrap(true);
        arp::ui::TextRoles::apply(m_readonlyHint, arp::ui::TextRole::Hint);
        m_readonlyHint->hide();

        QWidget *body = new QWidget(this);
        QVBoxLayout *content = new QVBoxLayout(body);
        content->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
        content->setSpacing(gap * 2);
        content->addWidget(sectionTitle(StudioUi::tr("当前连接"), body));
        content->addWidget(formColumn(now, body));
        content->addSpacing(gap * 3);
        content->addWidget(sectionTitle(StudioUi::tr("连接到另一个配置库"), body));
        content->addWidget(hint);
        content->addWidget(formColumn(other, body));
        content->addLayout(buttons);
        content->addWidget(m_readonlyHint);
        content->addWidget(m_result);
        content->addStretch(1);

        QScrollArea *scroll = new QScrollArea(this);
        scroll->setWidget(body);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        QVBoxLayout *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->addWidget(scroll);

        connect(m_kind, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
                this, [this](int) { updateKind(); });
        connect(m_pickFile, &QPushButton::clicked, this, [this]() { pickDatabaseFile(); });
        connect(load, &QPushButton::clicked, this, [this]() { loadFile(); });
        connect(saveAs, &QPushButton::clicked, this, [this]() { saveFile(); });
        connect(test, &QPushButton::clicked, this, [this]() { testConnection(); });
        connect(m_switch, &QPushButton::clicked, this, [this]() { switchConnection(); });
        connect(context->store(), &StudioStore::changed, this, [this]() { refreshCurrent(); });
        refreshCurrent();
        fillFromCurrent();
        updateKind();
    }

    QString pageKey() const override { return m_key; }
    QString pageTitle() const override { return StudioUi::tr("连接配置"); }

    void runCheck(StudioContext *context) override {
        if (context == nullptr) {
            return;
        }
        arp::db::DatabaseConfig config;
        QString err;
        if (!formConfig(&config, &err)) {
            context->report(MessageLevel::Error, moduleName(), err, pageKey());
            return;
        }
        if (!isFileDatabase() && !qEnvironmentVariableIsSet(kPasswordEnv)) {
            context->report(
                MessageLevel::Warning, moduleName(),
                StudioUi::tr("环境变量 %1 未设置，切换关系库连接前请先在本机环境设置口令")
                    .arg(QLatin1String(kPasswordEnv)),
                pageKey());
            return;
        }
        context->report(MessageLevel::Info, moduleName(),
                        StudioUi::tr("%1：检查通过").arg(pageTitle()), pageKey());
    }

    void setEditable(bool editable) override {
        ConfigPage::setEditable(editable);
        m_switch->setEnabled(editable);
        if (m_readonlyHint != nullptr) {
            m_readonlyHint->setVisible(!editable);
        }
    }

private:
    QString currentDriver() const { return m_kind->currentData().toString(); }
    bool isFileDatabase() const { return currentDriver() == QLatin1String("sqlite"); }

    void refreshCurrent() {
        arp::db::Database *db = m_context->database();
        const QString none = StudioUi::tr("—");
        for (int i = 0; i < m_nowRows.size(); ++i) {
            m_nowRows.at(i)->setVisible(db != nullptr);
        }
        if (db == nullptr) {
            m_state->setText(StudioUi::tr("没有连接配置库，界面显示示例数据，不写库。"));
            arp::ui::StatusColors::apply(m_state, arp::ui::StatusTone::LowAlarm);
            return;
        }
        m_state->setText(StudioUi::tr("已连接"));
        arp::ui::StatusColors::apply(m_state, arp::ui::StatusTone::Normal);
        const QString driver = db->driver().toLower();
        const bool file = driver == QLatin1String("sqlite");
        m_nowKind->setText(driverTitle(driver));
        m_nowHost->setText(file || db->host().isEmpty() ? StudioUi::tr("本机") : db->host());
        m_nowPort->setText(db->port() == 0 ? StudioUi::tr("缺省") : QString::number(db->port()));
        m_nowNameCaption->setText(nameCaption(driver));
        m_nowName->setText(db->databaseName().isEmpty() ? none : db->databaseName());
        m_nowUser->setText(db->user().isEmpty() ? none : db->user());
    }

    /* 下面的表单先填上当前连接，改一两项就能连另一个库。 */
    void fillFromCurrent() {
        arp::db::Database *db = m_context->database();
        if (db == nullptr) {
            return;
        }
        arp::db::DatabaseConfig config;
        config.driver = db->driver();
        config.host = db->host();
        config.port = db->port();
        config.database = db->databaseName();
        config.user = db->user();
        fillForm(config);
    }

    void fillForm(const arp::db::DatabaseConfig &config) {
        const int index = m_kind->findData(config.driver.toLower());
        if (index >= 0) {
            m_kind->setCurrentIndex(index);
        }
        m_host->setText(config.host);
        m_port->setValue(config.port);
        m_name->setText(config.database);
        m_user->setText(config.user);
        updateKind();
    }

    /* 库类型变了：SQLite 只要库文件，不用主机、端口、账号和口令。 */
    void updateKind() {
        const bool file = isFileDatabase();
        m_hostCaption->setVisible(!file);
        m_host->setVisible(!file);
        m_portCaption->setVisible(!file);
        m_port->setVisible(!file);
        m_userCaption->setVisible(!file);
        m_user->setVisible(!file);
        m_pickFile->setVisible(file);
        m_nameCaption->setText(nameCaption(currentDriver()));
        m_name->setPlaceholderText(file ? StudioUi::tr("库文件的路径")
                                        : StudioUi::tr("配置库的名字"));
        // 口令一行只说从哪里取、本机设了没有；没设时用提醒色，设了用普通字。
        if (file) {
            m_password->setText(StudioUi::tr("SQLite 不用口令"));
            arp::ui::StatusColors::apply(m_password, arp::ui::StatusTone::Normal);
        } else if (qEnvironmentVariableIsSet(kPasswordEnv)) {
            m_password->setText(
                StudioUi::tr("取自环境变量 %1（本机已设置）").arg(QLatin1String(kPasswordEnv)));
            arp::ui::StatusColors::apply(m_password, arp::ui::StatusTone::Normal);
        } else {
            m_password->setText(
                StudioUi::tr("取自环境变量 %1（本机未设置）").arg(QLatin1String(kPasswordEnv)));
            arp::ui::StatusColors::apply(m_password, arp::ui::StatusTone::LowAlarm);
        }
    }

    /* 表单里的连接配置。驱动库按库类型在程序目录、构建树里找（StudioApp::findDriverLibrary）。 */
    bool formConfig(arp::db::DatabaseConfig *config, QString *error) const {
        const QString driver = currentDriver();
        for (size_t i = 0; i < sizeof(kDrivers) / sizeof(kDrivers[0]); ++i) {
            if (driver == QLatin1String(kDrivers[i].driver)) {
                config->library = QLatin1String(kDrivers[i].library);
            }
        }
        config->driver = driver;
        config->database = m_name->text().trimmed();
        if (config->database.isEmpty()) {
            *error = StudioUi::tr("先填%1。").arg(nameCaption(driver));
            return false;
        }
        if (!isFileDatabase()) {
            config->host = m_host->text().trimmed();
            config->port = m_port->value();
            config->user = m_user->text().trimmed();
            config->passwordEnv = QLatin1String(kPasswordEnv);
        }
        return true;
    }

    void showResult(bool ok, const QString &text) {
        m_result->setText(text);
        arp::ui::StatusColors::apply(m_result,
                                     ok ? arp::ui::StatusTone::Normal : arp::ui::StatusTone::Alarm);
    }

    void pickDatabaseFile() {
        const QString path =
            QFileDialog::getOpenFileName(this, StudioUi::tr("选择库文件"), m_name->text(),
                                         StudioUi::tr("SQLite 库文件 (*.sqlite *.db)"));
        if (!path.isEmpty()) {
            m_name->setText(path);
        }
    }

    void loadFile() {
        const QString path = QFileDialog::getOpenFileName(
            this, StudioUi::tr("连接配置文件"), QString(), StudioUi::tr("连接配置 (*.ini)"));
        if (path.isEmpty()) {
            return;
        }
        arp::db::DatabaseConfig config;
        QString error;
        if (!arp::db::Database::loadConfig(path, &config, &error)) {
            showResult(false, StudioUi::tr("读不了这个文件：%1").arg(error));
            return;
        }
        if (m_kind->findData(config.driver.toLower()) < 0) {
            showResult(false, StudioUi::tr("不认识的库类型：%1").arg(config.driver));
            return;
        }
        fillForm(config);
        showResult(true, StudioUi::tr("已读入 %1。").arg(QFileInfo(path).fileName()));
    }

    /* 另存成连接配置文件：七个键（qt/src/operate/db/README.md），口令只写变量名。驱动库在程序目录里时
     * 只写库名，换了安装目录照样能用；在别处（构建树）时写找到的路径。 */
    void saveFile() {
        arp::db::DatabaseConfig config;
        QString error;
        if (!formConfig(&config, &error)) {
            showResult(false, error);
            return;
        }
        const QString path = QFileDialog::getSaveFileName(
            this, StudioUi::tr("另存为连接配置文件"), QString(), StudioUi::tr("连接配置 (*.ini)"));
        if (path.isEmpty()) {
            return;
        }
        QString library = StudioApp::findDriverLibrary(config.library);
        if (QFileInfo(library).absolutePath() == QCoreApplication::applicationDirPath()) {
            library = config.library;
        }
        QString text;
        text += QStringLiteral(
            "; 系统维护「连接配置」页写的连接配置。口令不写在本文件中，只从 password_env "
            "指的环境变量读。\n");
        text += QStringLiteral("driver=") + config.driver + QLatin1Char('\n');
        text += QStringLiteral("library=") + library + QLatin1Char('\n');
        text += QStringLiteral("host=") + config.host + QLatin1Char('\n');
        text += QStringLiteral("port=") + QString::number(config.port) + QLatin1Char('\n');
        text += QStringLiteral("database=") + config.database + QLatin1Char('\n');
        text += QStringLiteral("user=") + config.user + QLatin1Char('\n');
        text += QStringLiteral("password_env=") + config.passwordEnv + QLatin1Char('\n');
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            file.write(text.toUtf8()) < 0) {
            showResult(false, StudioUi::tr("写不了 %1：%2").arg(path, file.errorString()));
            return;
        }
        file.close();
        showResult(true, StudioUi::tr("已另存为 %1。").arg(path));
    }

    void testConnection() {
        arp::db::DatabaseConfig config;
        QString error;
        if (!formConfig(&config, &error)) {
            showResult(false, error);
            return;
        }
        config.library = StudioApp::findDriverLibrary(config.library);
        arp::db::Database probe;
        if (!probe.loadFromConfig(config, QString(), &error) || !probe.open(&error)) {
            showResult(false, StudioUi::tr("连接失败：%1").arg(error));
            m_context->report(MessageLevel::Error, moduleName(), StudioUi::tr("连接失败：%1").arg(error), m_key);
            return;
        }
        probe.close();
        showResult(true, StudioUi::tr("连接成功。"));
        m_context->report(MessageLevel::Info, moduleName(), StudioUi::tr("测试连接成功"), m_key);
    }

    void switchConnection() {
        arp::db::DatabaseConfig config;
        QString error;
        if (!formConfig(&config, &error)) {
            showResult(false, error);
            return;
        }
        config.library = StudioApp::findDriverLibrary(config.library);
        // 切换后各页都要从新库重读：先关掉其余的页，有未保存修改的逐页问「保存 / 不保存 / 取消」，
        // 没有修改时不再多问一句。取消任何一页就不切换。
        if (!m_context->closePages(QStringList(), m_key)) {
            showResult(false, StudioUi::tr("没有切换：还有页面没有关闭。"));
            return;
        }
        if (!m_context->store()->connectDb(config, &error)) {
            showResult(false, StudioUi::tr("切换失败，仍用原来的库：%1").arg(error));
            m_context->report(MessageLevel::Error, moduleName(), StudioUi::tr("切换失败：%1").arg(error), m_key);
            return;
        }
        showResult(true, StudioUi::tr("已切换到这个库。"));
        m_context->report(MessageLevel::Info, moduleName(), StudioUi::tr("已切换配置库"), m_key);
    }

    QString m_key;
    StudioContext *m_context;
    QLabel *m_state;
    QLabel *m_nowKind;
    QLabel *m_nowHost;
    QLabel *m_nowPort;
    QLabel *m_nowNameCaption;
    QLabel *m_nowName;
    QLabel *m_nowUser;
    QComboBox *m_kind;
    QLabel *m_hostCaption;
    QLineEdit *m_host;
    QLabel *m_portCaption;
    QSpinBox *m_port;
    QLabel *m_nameCaption;
    QLineEdit *m_name;
    QPushButton *m_pickFile;
    QLabel *m_userCaption;
    QLineEdit *m_user;
    QList<QWidget *> m_nowRows;  // 当前连接里状态以下的几行（标签和值），没接库时藏起来
    QLabel *m_password;
    QLabel *m_readonlyHint;
    QLabel *m_result;
    QPushButton *m_switch;
};

ConfigPage *createUsersPage(const QString &key, StudioContext *context, QWidget *parent) {
    RecordPage *page = new RecordPage(key, StudioUi::tr("用户与权限"), moduleName(), context, parent);
    const char *tables[] = {"CFGSYSUSER", "CFGSYSUSERGROUP", "STDUSERGROUPAUTHORITY"};
    const QString titles[] = {StudioUi::tr("用户"), StudioUi::tr("用户组"), StudioUi::tr("标准权限组")};
    for (int i = 0; i < 3; ++i) {
        RecordGridSpec grid;
        grid.table = QLatin1String(tables[i]);
        grid.title = titles[i];
        page->addGrid(grid);
    }
    return page;
}

ConfigPage *createConnectionPage(const QString &key, StudioContext *context, QWidget *parent) {
    return new ConnectionPage(key, context, parent);
}

}  // namespace

MaintenanceSection::MaintenanceSection(const StudioRegistry *registry) : m_registry(registry) {}

QString MaintenanceSection::title() const {
    return StudioUi::tr("系统维护");
}

QWidget *MaintenanceSection::createWidget(StudioContext *context, QWidget *parent) {
    return new MaintenanceNavigator(m_registry, context, parent);
}

QString MaintenanceSection::selectedPageKey(QWidget *widget) const {
    NavigatorTree *tree = static_cast<NavigatorTree *>(widget);
    return tree == nullptr ? QString() : tree->selectedPageKey();
}

void registerMaintenancePages(StudioRegistry *registry) {
    registry->addPageFactory(QStringLiteral("maint.users"), createUsersPage);
    registry->addPageFactory(QStringLiteral("maint.connection"), createConnectionPage);
}

}  // namespace studio
}  // namespace arp
