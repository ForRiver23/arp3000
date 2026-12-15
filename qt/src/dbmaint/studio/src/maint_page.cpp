#include "arp/dbmaint/register_studio.h"

#include "arp/db/database.h"
#include "arp/studio/config_page.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "maint_window.h"
#include "session.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QPointer>
#include <QVBoxLayout>

#include <memory>
#include <vector>

namespace arp {
namespace dbmaint {

namespace {

QString trMaint(const char *text) {
    return QCoreApplication::translate("arp::dbmaint::MaintPage", text);
}

/* 数据库维护窗口嵌成文档页。没接库时用空的内存会话，页面里提示先连接配置库；接库时把配置库指针
 * 交给界面线程面板，并由 MaintWindow 提取 DatabaseConfig 让后台工作线程独立开关连接（单连接
 * SQLite 内存库在当前线程串行），绝不跨线程共享同一 QSqlDatabase。左边配置导航「数据库维护」下的
 * 六个节点打开这一页时带上项的键（"import"……"history"），经 focusObject 切过去。 */
class MaintPage : public arp::studio::ConfigPage {
public:
    MaintPage(arp::studio::StudioContext *context, QWidget *parent)
        : ConfigPage(parent)
        , m_context(context)
        , m_boundDatabase(nullptr)
        , m_window(new MaintWindow(this)) {
        setObjectName(QStringLiteral("page.maint.dbmaint"));
        m_window->setWindowFlags(Qt::Widget);
        bindDatabase(context != nullptr ? context->database() : nullptr, true);
        /* 写回系统参数时，版本记录的修改人取组态工具当前登录的用户。 */
        const auto followUser = [this, context]() {
            if (context == nullptr) {
                return;
            }
            const arp::ui::Session &session = context->session();
            m_window->setOperatorName(session.isLoggedIn() ? session.userName() : QString());
        };
        followUser();
        if (context != nullptr) {
            connect(context, &arp::studio::StudioContext::sessionChanged, this, followUser);
            if (context->store() != nullptr) {
                connect(context->store(), &arp::studio::StudioStore::databaseAboutToChange, this,
                        [this]() { bindDatabase(nullptr, false); });
                connect(context->store(), &arp::studio::StudioStore::databaseChanged, this,
                        [this](arp::db::Database *db) { bindDatabase(db, false); });
                connect(context->store(), &arp::studio::StudioStore::changed, this, [this]() {
                    if (m_context != nullptr && m_context->database() != m_boundDatabase) {
                        bindDatabase(m_context->database(), false);
                    }
                });
            }
        }
        connect(m_window, &MaintWindow::busyChanged, this, [this](bool busy) {
            if (!busy) {
                m_retiredSessions.clear();
            }
        });
        connect(m_window, &MaintWindow::archiveBusyChanged, this,
                [this](bool busy) { emit modifiedChanged(busy); });
        QVBoxLayout *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->addWidget(m_window);
        m_window->start();
    }

    /* 窗口里的后台线程还在用会话，先删窗口停完工作线程，再释放当前与退役会话。 */
    ~MaintPage() override {
        delete m_window;
        m_window = nullptr;
        m_session.reset();
        m_retiredSessions.clear();
    }

    QString pageKey() const override { return QStringLiteral("maint.dbmaint"); }
    QString pageTitle() const override { return trMaint("数据库维护"); }
    bool isModified() const override { return m_window != nullptr && m_window->isArchiveBusy(); }
    bool save(QString *error) override {
        if (m_window != nullptr && m_window->isArchiveBusy()) {
            if (error != nullptr) {
                *error = trMaint("数据库维护长操作正在执行，请等待完成或取消后再关闭页面或切换配置库");
            }
            return false;
        }
        return true;
    }
    void focusObject(const QString &objectKey) override {
        if (m_window != nullptr) {
            m_window->selectPage(objectKey);
        }
    }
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
        if (m_window != nullptr) {
            m_window->setEditable(editable);
        }
    }

protected:
    void closeEvent(QCloseEvent *event) override {
        if (m_window != nullptr && m_window->isArchiveBusy()) {
            event->ignore();
            return;
        }
        ConfigPage::closeEvent(event);
    }

private:
    void retireCurrentSession() {
        if (!m_session) {
            return;
        }
        if (m_window != nullptr && m_window->isBusy()) {
            m_retiredSessions.push_back(std::move(m_session));
        } else {
            m_session.reset();
        }
    }

    void bindDatabase(arp::db::Database *database, bool initial) {
        if (!initial && database == m_boundDatabase) {
            return;
        }
        m_boundDatabase = database;
        if (database != nullptr) {
            arp::db::DatabaseConfig config;
            if (extractDatabaseConfig(database, &config) && !isSqliteMemoryDatabase(config)) {
                m_window->setDatabase(database);
                m_window->setSession(nullptr);
                retireCurrentSession();
            } else {
                std::unique_ptr<Session> next(new BorrowedDatabaseSession(database));
                m_window->setSession(next.get());
                m_window->setDatabase(database);
                retireCurrentSession();
                m_session = std::move(next);
            }
            return;
        }
        std::unique_ptr<Session> next(new MemorySession);
        m_window->setSession(next.get());
        m_window->setDatabase(nullptr);
        retireCurrentSession();
        m_session = std::move(next);
        if (initial && m_context != nullptr) {
            m_context->report(arp::studio::MessageLevel::Info, trMaint("数据库维护"),
                              trMaint("没有连接配置库，数据库维护只在示例数据上操作"), pageKey());
        }
    }

    QPointer<arp::studio::StudioContext> m_context;
    arp::db::Database *m_boundDatabase;
    std::unique_ptr<Session> m_session;
    std::vector<std::unique_ptr<Session> > m_retiredSessions;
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
