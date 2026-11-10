#include "maintenance_section.h"

#include "arp/db/database.h"
#include "arp/studio/config_page.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/record_page.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "arp/ui/widgets.h"
#include "studio_ui.h"

#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace arp {
namespace studio {

namespace {

QString moduleName() {
    return StudioUi::tr("系统维护");
}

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
            {StudioUi::tr("数据导入"), "maint.import"},
            {StudioUi::tr("数据库维护"), "maint.dbmaint"},
            {StudioUi::tr("连接配置"), "maint.connection"},
        };
        for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); ++i) {
            const QString key = QLatin1String(items[i].key);
            if (registry->canCreate(key)) {
                addNode(nullptr, items[i].text, key);
            }
        }
    }
};

/*
 * 连接配置：显示当前配置库连接，可以按另一个 ini 试连或切换。口令只从 ini 的 password_env
 * 指的环境变量读，这一页不收口令。
 */
class ConnectionPage : public ConfigPage {
public:
    ConnectionPage(const QString &key, StudioContext *context, QWidget *parent)
        : ConfigPage(parent),
          m_key(key),
          m_context(context),
          m_current(new QLabel(this)),
          m_path(new QLineEdit(this)),
          m_result(new arp::ui::WrapLabel(QString(), this)) {
        setObjectName(QStringLiteral("page.maint.connection"));
        const int gap = arp::ui::Metrics::gap();
        m_current->setWordWrap(true);
        m_current->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_path->setPlaceholderText(StudioUi::tr("连接配置文件（ini）"));
        QPushButton *browse = new QPushButton(StudioUi::tr("浏览…"), this);
        QPushButton *test = new QPushButton(StudioUi::tr("测试连接"), this);
        m_switch = new QPushButton(StudioUi::tr("切换到这个库"), this);
        test->setObjectName(QStringLiteral("connection.test"));
        m_switch->setObjectName(QStringLiteral("connection.switch"));

        QHBoxLayout *pathRow = new QHBoxLayout;
        pathRow->setSpacing(gap);
        pathRow->addWidget(m_path, 1);
        pathRow->addWidget(browse);
        QHBoxLayout *buttons = new QHBoxLayout;
        buttons->setSpacing(gap);
        buttons->addWidget(test);
        buttons->addWidget(m_switch);
        buttons->addStretch(1);

        arp::ui::Panel *now = new arp::ui::Panel(StudioUi::tr("当前连接"), this);
        now->bodyLayout()->addWidget(m_current);
        arp::ui::Panel *other = new arp::ui::Panel(StudioUi::tr("另一个配置库"), this);
        other->bodyLayout()->addLayout(pathRow);
        other->bodyLayout()->addLayout(buttons);
        other->bodyLayout()->addWidget(m_result);
        other->bodyLayout()->addWidget(new arp::ui::WrapLabel(
            StudioUi::tr("口令只从 ini 里 password_env 指定的环境变量读取（缺省 ARP_DB_PASSWORD），"
                         "这里不输入口令。切换前先保存或关闭有修改的页。"),
            other));

        QVBoxLayout *root = new QVBoxLayout(this);
        root->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
        root->setSpacing(gap * 2);
        root->addWidget(now);
        root->addWidget(other);
        root->addStretch(1);

        connect(browse, &QPushButton::clicked, this, [this]() {
            const QString path = QFileDialog::getOpenFileName(this, StudioUi::tr("连接配置文件"), QString(),
                                                              StudioUi::tr("连接配置 (*.ini)"));
            if (!path.isEmpty()) {
                m_path->setText(path);
            }
        });
        connect(test, &QPushButton::clicked, this, [this]() { testConnection(); });
        connect(m_switch, &QPushButton::clicked, this, [this]() { switchConnection(); });
        connect(context->store(), &StudioStore::changed, this, [this]() { refreshCurrent(); });
        refreshCurrent();
    }

    QString pageKey() const override { return m_key; }
    QString pageTitle() const override { return StudioUi::tr("连接配置"); }

    void setEditable(bool editable) override {
        ConfigPage::setEditable(editable);
        m_switch->setEnabled(editable);
    }

private:
    void refreshCurrent() {
        arp::db::Database *db = m_context->database();
        if (db == nullptr) {
            m_current->setText(StudioUi::tr("没有连接配置库。界面显示合成数据，不写库。"));
            return;
        }
        m_current->setText(StudioUi::tr("驱动 %1，驱动库 %2，库 %3，用户 %4，口令变量 %5")
                               .arg(db->driver(), db->libraryName(), db->databaseName(), db->user(),
                                    db->passwordEnv()));
    }

    void testConnection() {
        arp::db::Database probe;
        QString error;
        if (m_path->text().trimmed().isEmpty()) {
            m_result->setText(StudioUi::tr("先选连接配置文件。"));
            return;
        }
        if (!probe.loadFromIni(m_path->text().trimmed(), &error) || !probe.open(&error)) {
            m_result->setText(StudioUi::tr("连接失败：%1").arg(error));
            m_context->report(MessageLevel::Error, moduleName(), StudioUi::tr("连接失败：%1").arg(error), m_key);
            return;
        }
        probe.close();
        m_result->setText(StudioUi::tr("连接成功。"));
        m_context->report(MessageLevel::Info, moduleName(), StudioUi::tr("测试连接成功"), m_key);
    }

    void switchConnection() {
        if (QMessageBox::question(this, StudioUi::tr("切换配置库"),
                                  StudioUi::tr("切换后所有页都从新库重读，未保存的修改会丢失。继续？")) !=
            QMessageBox::Yes) {
            return;
        }
        QString error;
        if (!m_context->store()->connectDb(m_path->text().trimmed(), &error)) {
            m_result->setText(StudioUi::tr("切换失败：%1").arg(error));
            m_context->report(MessageLevel::Error, moduleName(), StudioUi::tr("切换失败：%1").arg(error), m_key);
            return;
        }
        m_context->report(MessageLevel::Info, moduleName(), StudioUi::tr("已切换配置库"), m_key);
    }

    QString m_key;
    StudioContext *m_context;
    QLabel *m_current;
    QLineEdit *m_path;
    arp::ui::WrapLabel *m_result;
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
    page->setNote(StudioUi::tr("口令只显示「已设置 / 未设置」，这里不改口令。"));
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
