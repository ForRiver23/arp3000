#include "studio_app.h"

#include "arp/db/database.h"
#include "arp/operate/db_user_directory.h"
#include "arp/studio/register_studio.h"
#include "arp/ui/login_dialog.h"
#include "arp/ui/session_subscriber.h"
#include "store_user_directory.h"
#include "studio_modules.h"
#include "studio_ui.h"
#include "studio_window.h"
#include "synthetic_fixture.h"

#include <QTimer>

namespace arp {
namespace studio {

namespace {

QString appModule() {
    return StudioUi::tr("组态工具");
}

}  // namespace

StudioApp::StudioApp(QObject *parent)
    : QObject(parent),
      m_context(&m_store, &m_log),
      m_login(nullptr),
      m_subscriber(nullptr) {}

StudioApp::~StudioApp() {
    m_window.reset();
    delete m_login;
    m_store.detach();
    if (m_database) {
        m_database->close();
    }
}

bool StudioApp::openDatabase(const QString &iniPath, QString *error) {
    std::unique_ptr<arp::db::Database> database(new arp::db::Database);
    if (!database->loadFromIni(iniPath, error) || !database->open(error)) {
        return false;
    }
    if (!m_store.attach(database.get(), error)) {
        database->close();
        return false;
    }
    m_database = std::move(database);
    m_log.append(MessageLevel::Info, appModule(),
                 StudioUi::tr("已连接配置库 %1 %2").arg(m_database->driver(), m_database->databaseName()));
    return true;
}

bool StudioApp::loadFixture(QString *error) {
    if (!fillSyntheticFixture(&m_store, error)) {
        return false;
    }
    m_log.append(MessageLevel::Warning, appModule(),
                 StudioUi::tr("没有连接配置库：界面显示合成数据，修改不写库。用 --db-config 指定配置库。"));
    return true;
}

void StudioApp::registerModules() {
    registerStudio(&m_registry);
    registerOtherModules(&m_registry);
}

StudioWindow *StudioApp::createWindow() {
    m_window.reset(new StudioWindow(&m_registry, &m_context));
    connect(m_window.get(), &StudioWindow::loginRequested, this, &StudioApp::onLoginRequested);
    connect(m_window.get(), &StudioWindow::logoutRequested, this, &StudioApp::logout);
    return m_window.get();
}

void StudioApp::startSessionChannel(const QString &channel) {
    if (m_subscriber == nullptr) {
        m_subscriber = new arp::ui::SessionSubscriber(this);
        connect(m_subscriber, &arp::ui::SessionSubscriber::sessionChanged, this, &StudioApp::onTaskbarSession);
    }
    m_subscriber->setChannelName(channel);
    m_subscriber->start();
}

void StudioApp::askLoginWithoutSession(int waitMs) {
    QTimer::singleShot(waitMs, this, [this]() {
        if (!m_context.session().isLoggedIn() && m_window) {
            onLoginRequested();
        }
    });
}

arp::ui::UserDirectory *StudioApp::userDirectory() {
    if (!m_directory) {
        if (m_store.database() != nullptr) {
            m_directory.reset(new arp::operate::DbUserDirectory(m_store.database()));
        } else {
            m_directory.reset(new StoreUserDirectory(&m_store));
        }
    }
    return m_directory.get();
}

bool StudioApp::login(const QString &userName, const QString &password, QString *error) {
    arp::ui::Role role = arp::ui::Role::Monitor;
    if (!userDirectory()->authenticate(userName, password, &role, error)) {
        return false;
    }
    arp::ui::Session session;
    session.begin(userName, role);
    m_context.setSession(session, SessionOrigin::Local);
    m_log.append(MessageLevel::Info, appModule(), StudioUi::tr("%1 已登录").arg(userName));
    return true;
}

void StudioApp::logout() {
    if (!m_context.session().isLoggedIn()) {
        return;
    }
    const QString name = m_context.session().userName();
    m_context.setSession(arp::ui::Session(), SessionOrigin::None);
    m_log.append(MessageLevel::Info, appModule(), StudioUi::tr("%1 已注销").arg(name));
}

void StudioApp::onLoginRequested() {
    if (m_login == nullptr) {
        m_login = new arp::ui::LoginDialog(m_window.get());
        m_login->setDurationVisible(false);
        connect(m_login, &arp::ui::LoginDialog::loginRequested, this, [this]() {
            QString error;
            if (login(m_login->userName(), m_login->password(), &error)) {
                m_login->clearSecret();
                m_login->accept();
            } else {
                m_login->showError(error);
            }
        });
    }
    /* 连接配置页可能换了库，每次登录都按当前的库重建用户目录。 */
    m_directory.reset();
    m_login->setUsers(userDirectory()->users());
    m_login->open();
}

void StudioApp::onTaskbarSession(bool loggedIn, const QString &userName, int role) {
    if (loggedIn) {
        arp::ui::Session session;
        session.begin(userName, static_cast<arp::ui::Role>(role));
        m_context.setSession(session, SessionOrigin::Taskbar);
        m_log.append(MessageLevel::Info, appModule(), StudioUi::tr("任务栏登录：%1").arg(userName));
        return;
    }
    if (m_context.sessionOrigin() == SessionOrigin::Taskbar) {
        m_context.setSession(arp::ui::Session(), SessionOrigin::None);
        m_log.append(MessageLevel::Info, appModule(), StudioUi::tr("任务栏已注销，组态工具转为只读"));
    }
}

StudioStore *StudioApp::store() {
    return &m_store;
}

MessageLog *StudioApp::messages() {
    return &m_log;
}

StudioContext *StudioApp::context() {
    return &m_context;
}

StudioRegistry *StudioApp::registry() {
    return &m_registry;
}

StudioWindow *StudioApp::window() const {
    return m_window.get();
}

}  // namespace studio
}  // namespace arp
