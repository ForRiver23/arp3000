#include "arp/dbmaint/register_studio.h"

#include "arp/db/database.h"
#include "arp/studio/config_page.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "session.h"
#include "maint_window.h"

#include <QCoreApplication>
#include <QVBoxLayout>

#include <memory>

namespace arp {
namespace dbmaint {

namespace {

QString trMaint(const char *text) {
    return QCoreApplication::translate("arp::dbmaint::MaintPage", text);
}

/* 维护会话接到组态工具已经打开的配置库连接上（不转让所有权）。 */
class StudioDatabaseSession : public Session {
public:
    explicit StudioDatabaseSession(arp::db::Database *database) : m_database(database) {}

    bool isOpen() const override { return m_database != nullptr && m_database->isOpen(); }
    bool exec(const QString &sql, QString *errorMessage) override {
        return isOpen() && m_database->exec(sql, errorMessage);
    }
    bool query(const QString &sql, RowCallback callback, void *userData, QString *errorMessage) override {
        return isOpen() && m_database->query(sql, callback, userData, errorMessage);
    }
    SqlDialect dialect() const override {
        return m_database != nullptr ? sessionDialectOf(m_database->driver()) : SqlDialectOracle;
    }
    arp::db::Database *database() const override { return m_database; }

private:
    arp::db::Database *m_database;
};

/* 数据库维护窗口嵌成文档页。没接库时用空的内存会话，页面里提示先连接配置库。左边配置导航
 * 「数据库维护」下的六个节点打开这一页时带上项的键（"import"……"history"），
 * 经 focusObject 切过去。 */
class MaintPage : public arp::studio::ConfigPage {
public:
    MaintPage(arp::studio::StudioContext *context, QWidget *parent)
        : ConfigPage(parent), m_window(new MaintWindow(this)) {
        setObjectName(QStringLiteral("page.maint.dbmaint"));
        if (context->database() != nullptr) {
            m_session.reset(new StudioDatabaseSession(context->database()));
        } else {
            m_session.reset(new MemorySession);
            context->report(arp::studio::MessageLevel::Info, trMaint("数据库维护"),
                            trMaint("没有连接配置库，数据库维护只在示例数据上操作"), pageKey());
        }
        m_window->setWindowFlags(Qt::Widget);
        m_window->setSession(m_session.get());
        m_window->setDatabase(context->database());
        /* 写回系统参数时，版本记录的修改人取组态工具当前登录的用户。 */
        const auto followUser = [this, context]() {
            const arp::ui::Session &session = context->session();
            m_window->setOperatorName(session.isLoggedIn() ? session.userName() : QString());
        };
        followUser();
        connect(context, &arp::studio::StudioContext::sessionChanged, this, followUser);
        QVBoxLayout *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->addWidget(m_window);
        m_window->start();
    }

    /* 窗口里的后台线程还在用会话，先删窗口再让成员析构。 */
    ~MaintPage() override { delete m_window; }

    QString pageKey() const override { return QStringLiteral("maint.dbmaint"); }
    QString pageTitle() const override { return trMaint("数据库维护"); }
    void focusObject(const QString &objectKey) override { m_window->selectPage(objectKey); }
    void runCheck(arp::studio::StudioContext *context) override {
        if (context == nullptr) {
            return;
        }
        if (context->database() == nullptr) {
            context->report(arp::studio::MessageLevel::Warning, trMaint("数据库维护"),
                            trMaint("当前未连接配置库，仅显示示例数据"), pageKey());
            return;
        }
        context->report(arp::studio::MessageLevel::Info, trMaint("数据库维护"),
                        trMaint("数据库维护：配置库连接正常"), pageKey());
    }
    void setEditable(bool editable) override {
        ConfigPage::setEditable(editable);
        m_window->setEditable(editable);
    }

private:
    std::unique_ptr<Session> m_session;
    MaintWindow *m_window;
};

}  // namespace

void registerStudio(arp::studio::StudioRegistry *registry) {
    registry->addPageFactory(QStringLiteral("maint.dbmaint"),
                             [](const QString &, arp::studio::StudioContext *context, QWidget *parent)
                                 -> arp::studio::ConfigPage * { return new MaintPage(context, parent); });
}

}  // namespace dbmaint
}  // namespace arp
