#include "arp/studio/studio_app.h"

#include "arp/db/database.h"
#include "arp/operate/db_user_directory.h"
#include "arp/ui/login_dialog.h"
#include "arp/ui/session_subscriber.h"
#include "store_user_directory.h"
#include "studio_ui.h"
#include "arp/studio/studio_window.h"
#include "synthetic_fixture.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QToolBox>

namespace arp {
namespace studio {

namespace {

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

/* 驱动库 name（如 arp_db_mysql）在各平台上的文件名。 */
QStringList driverFileNames(const QString &name) {
    QStringList names;
#if defined(Q_OS_WIN)
    names << name + QStringLiteral(".dll");
#elif defined(Q_OS_MAC)
    names << QStringLiteral("lib") + name + QStringLiteral(".so")
          << QStringLiteral("lib") + name + QStringLiteral(".dylib")
          << name + QStringLiteral(".dylib");
#else
    names << QStringLiteral("lib") + name + QStringLiteral(".so") << name + QStringLiteral(".so");
#endif
    return names;
}

/* 定位 SQLite 建表脚本：安装布局 ../share/arp3000/db/sqlite/01_schema.sql，或源码树向上查找
 * db/ghlxagc-scada/sqlite/01_schema.sql。 */
QString findSqliteSchema() {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString installed =
        QDir::cleanPath(QDir(appDir).filePath(QStringLiteral("../share/arp3000/db/sqlite/01_schema.sql")));
    if (QFileInfo::exists(installed)) {
        return installed;
    }
    const QString rel = QStringLiteral("db/ghlxagc-scada/sqlite/01_schema.sql");
    QStringList starts;
    starts << QDir::currentPath() << appDir;
    for (int s = 0; s < starts.size(); ++s) {
        QDir walk(starts.at(s));
        for (int depth = 0; depth < 8; ++depth) {
            const QString candidate = walk.filePath(rel);
            if (QFileInfo::exists(candidate)) {
                return QFileInfo(candidate).absoluteFilePath();
            }
            if (!walk.cdUp()) {
                break;
            }
        }
    }
    return QString();
}

QString defaultSampleDirectory() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty()) {
        base = QDir::tempPath();
    }
    return QDir(base).filePath(QStringLiteral("arp3000"));
}

bool writeSqliteIni(const QString &iniPath, const QString &driverPath, const QString &dbPath,
                    QString *error) {
    QSaveFile file(iniPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        setError(error, StudioUi::tr("无法写入示例库配置 %1：%2").arg(iniPath, file.errorString()));
        return false;
    }
    const QByteArray text =
        QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
            .arg(driverPath, dbPath)
            .toUtf8();
    if (file.write(text) != text.size() || !file.commit()) {
        setError(error, StudioUi::tr("无法保存示例库配置 %1：%2").arg(iniPath, file.errorString()));
        return false;
    }
    return true;
}

bool tableExists(arp::db::Database *db, const QString &table) {
    QList<DbRow> rows;
    QString ignored;
    return db != nullptr &&
           db->queryRows(QStringLiteral("SELECT COUNT(*) FROM \"") + table + QStringLiteral("\""),
                         QList<DbParam>(), &rows, &ignored);
}

}  // namespace

StudioApp::StudioApp(const StudioProduct &product, QObject *parent)
    : QObject(parent),
      m_product(product),
      m_sampleDatabase(false),
      m_context(&m_store, &m_log),
      m_login(nullptr),
      m_subscriber(nullptr) {
    connect(&m_store, &StudioStore::databaseAboutToChange, this,
            &StudioApp::onDatabaseAboutToChange);
    connect(&m_store, &StudioStore::databaseChanged, this, &StudioApp::onDatabaseChanged);
}

StudioApp::~StudioApp() {
    m_window.reset();
    delete m_login;
    m_directory.reset();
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
    m_dbConfigPath = QFileInfo(iniPath).absoluteFilePath();
    // 通过 --db-config 显式连接本地示例 SQLite 库（sample.sqlite）时，同样允许预置空口令用户登录。
    m_sampleDatabase =
        m_database->driver().compare(QLatin1String("sqlite"), Qt::CaseInsensitive) == 0 &&
        QFileInfo(m_database->databaseName())
                .fileName()
                .compare(QLatin1String("sample.sqlite"), Qt::CaseInsensitive) == 0;
    m_directory.reset();
    m_log.append(
        MessageLevel::Info, m_product.title,
        StudioUi::tr("已连接配置库 %1 %2").arg(m_database->driver(), m_database->databaseName()));
    return true;
}

QString StudioApp::findDriverLibrary(const QString &name) {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QDir dir(appDir);
    const QString dirName = dir.dirName();
    QStringList searchDirs;
    // Linux 构建树与 FHS 安装布局下，可执行文件在 bin/，驱动共享库在 ../lib（或 ../lib64）。
    searchDirs << appDir << QDir::cleanPath(dir.filePath(QStringLiteral("../lib")))
               << QDir::cleanPath(dir.filePath(QStringLiteral("../lib64")))
               << QDir::cleanPath(dir.filePath(QStringLiteral("../bin")))
               << QDir::cleanPath(dir.filePath(QStringLiteral("../operate")))
               << QDir::cleanPath(dir.filePath(QStringLiteral("../../operate")));
    if (!dirName.isEmpty()) {
        searchDirs << QDir::cleanPath(dir.filePath(QStringLiteral("../../operate/") + dirName));
    }
    const QStringList names = driverFileNames(name);
    for (int d = 0; d < searchDirs.size(); ++d) {
        for (int n = 0; n < names.size(); ++n) {
            const QString candidate = QDir(searchDirs.at(d)).filePath(names.at(n));
            if (QFileInfo::exists(candidate)) {
                return candidate;
            }
        }
    }
    return name;
}

bool StudioApp::openSampleDatabase(
    QString *error, const QString &directory,
    const std::function<bool(arp::db::Database *, QString *)> &seedExtras) {
    QString localError;
    QString *err = error != nullptr ? error : &localError;
    const QString targetDir = directory.trimmed().isEmpty() ? defaultSampleDirectory() : directory;
    if (!QDir().mkpath(targetDir)) {
        setError(err, StudioUi::tr("无法创建示例配置库目录：%1").arg(targetDir));
        return false;
    }
    const QString driverPath = findDriverLibrary(QStringLiteral("arp_db_sqlite"));
    const QString dbPath = QDir(targetDir).filePath(QStringLiteral("sample.sqlite"));
    const QString iniPath = QDir(targetDir).filePath(QStringLiteral("sample.ini"));
    if (!writeSqliteIni(iniPath, driverPath, dbPath, err)) {
        return false;
    }
    std::unique_ptr<arp::db::Database> database(new arp::db::Database);
    if (!database->loadFromIni(iniPath, err) || !database->open(err)) {
        return false;
    }
    const bool fresh = !tableExists(database.get(), QStringLiteral("CFGSITE"));
    if (fresh) {
        const QString schemaPath = findSqliteSchema();
        if (schemaPath.isEmpty()) {
            database->close();
            setError(err, StudioUi::tr("找不到 SQLite 建表脚本 db/ghlxagc-scada/sqlite/01_schema.sql"));
            return false;
        }
        int statements = 0;
        if (!database->execScript(schemaPath, &statements, err)) {
            database->close();
            return false;
        }
    }
    if (!m_store.attach(database.get(), err)) {
        database->close();
        return false;
    }
    if (fresh) {
        if (!fillSyntheticFixture(&m_store, err)) {
            m_store.detach();
            database->close();
            return false;
        }
    } else if (!ensureSyntheticUnits(&m_store, err)) {
        m_store.detach();
        database->close();
        return false;
    }
    if (seedExtras) {
        if (!seedExtras(database.get(), err) || !m_store.reload(err)) {
            m_store.detach();
            database->close();
            return false;
        }
    }
    m_database = std::move(database);
    m_dbConfigPath = QFileInfo(iniPath).absoluteFilePath();
    m_sampleDatabase = true;
    m_directory.reset();
    const QString nativeDb = QDir::toNativeSeparators(m_database->databaseName());
    m_log.append(MessageLevel::Info, m_product.title,
                 fresh ? StudioUi::tr("已初始化并连接示例配置库 sqlite %1（修改会写入库）").arg(nativeDb)
                       : StudioUi::tr("已连接示例配置库 sqlite %1（修改会写入库）").arg(nativeDb));
    return true;
}

bool StudioApp::loadFixture(QString *error) {
    if (!fillSyntheticFixture(&m_store, error)) {
        return false;
    }
    m_dbConfigPath.clear();
    m_sampleDatabase = false;
    m_directory.reset();
    m_log.append(MessageLevel::Warning, m_product.title,
                 StudioUi::tr("没有连接配置库：界面显示示例数据，修改不写库。"));
    return true;
}

QString StudioApp::databaseConfigPath() const { return m_dbConfigPath; }

bool StudioApp::isSampleDatabase() const {
    return m_sampleDatabase && m_store.database() != nullptr;
}

void StudioApp::registerModules() {
    if (m_product.registerModules) {
        m_product.registerModules(&m_registry);
    }
}

StudioWindow *StudioApp::createWindow() {
    m_window.reset(new StudioWindow(&m_registry, &m_context));
    m_window->setProduct(m_product.title, m_product.program, m_product.summary);
    m_window->setMaintenanceOnly(m_product.maintenanceOnly);
    connect(m_window.get(), &StudioWindow::loginRequested, this, &StudioApp::onLoginRequested);
    connect(m_window.get(), &StudioWindow::logoutRequested, this, &StudioApp::logout);
    connect(&m_context, &StudioContext::sessionChanged, this, &StudioApp::applyAccess);
    applyAccess();
    return m_window.get();
}

const StudioProduct &StudioApp::product() const { return m_product; }

void StudioApp::applyAccess() {
    if (!m_product.maintenanceOnly || !m_window) {
        return;
    }
    const bool allowed = m_context.session().isLoggedIn() &&
                         m_context.session().role() == arp::ui::Role::Maintenance;
    if (!allowed) {
        m_window->setCloseAnswer(CloseAnswer::Discard);
        m_window->closeAllPages();
        m_window->setCloseAnswer(CloseAnswer::Ask);
    }
    m_window->navigator()->setEnabled(allowed);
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

void StudioApp::onDatabaseAboutToChange() {
    // 配置库即将切换或释放，立即释放用户目录，绝不保留指向旧 Database 的悬空指针。
    m_directory.reset();
}

void StudioApp::onDatabaseChanged(arp::db::Database *database) {
    m_directory.reset();
    if (m_database && database != m_database.get()) {
        m_database->close();
        m_database.reset();
    }
    m_sampleDatabase =
        database != nullptr &&
        database->driver().compare(QLatin1String("sqlite"), Qt::CaseInsensitive) == 0 &&
        QFileInfo(database->databaseName())
                .fileName()
                .compare(QLatin1String("sample.sqlite"), Qt::CaseInsensitive) == 0;
    if (database != nullptr && database->isOpen()) {
        m_directory.reset(new arp::operate::DbUserDirectory(database, m_sampleDatabase));
    }
}

arp::ui::UserDirectory *StudioApp::userDirectory() {
    if (!m_directory) {
        if (m_store.database() != nullptr) {
            m_directory.reset(new arp::operate::DbUserDirectory(m_store.database(), isSampleDatabase()));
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
    if (m_product.maintenanceOnly && role != arp::ui::Role::Maintenance) {
        if (error != nullptr) {
            *error = StudioUi::tr("%1 没有系统维护权限").arg(userName.trimmed());
        }
        return false;
    }
    const QString trimmed = userName.trimmed();
    const bool hadLocal =
        m_context.session().isLoggedIn() && m_context.sessionOrigin() == SessionOrigin::Local;
    const QString previousUser = hadLocal ? m_context.session().userName() : QString();
    arp::ui::Session session;
    session.begin(trimmed, role);
    m_context.setSession(session, SessionOrigin::Local);
    if (!previousUser.isEmpty() && previousUser != trimmed) {
        userDirectory()->recordLogout(previousUser, false);
    }
    userDirectory()->recordLogin(trimmed);
    m_log.append(MessageLevel::Info, m_product.title, StudioUi::tr("%1 已登录").arg(trimmed));
    return true;
}

void StudioApp::logout() {
    if (!m_context.session().isLoggedIn()) {
        return;
    }
    const QString name = m_context.session().userName();
    const bool localSession = m_context.sessionOrigin() == SessionOrigin::Local;
    m_context.setSession(arp::ui::Session(), SessionOrigin::None);
    if (localSession) {
        userDirectory()->recordLogout(name, false);
    }
    m_log.append(MessageLevel::Info, m_product.title, StudioUi::tr("%1 已注销").arg(name));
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
    if (loggedIn && m_product.maintenanceOnly &&
        static_cast<arp::ui::Role>(role) != arp::ui::Role::Maintenance) {
        m_log.append(
            MessageLevel::Warning, m_product.title,
            StudioUi::tr("任务栏登录的 %1 没有系统维护权限，请用维护用户登录").arg(userName));
        loggedIn = false;
    }
    if (loggedIn) {
        arp::ui::Session session;
        session.begin(userName, static_cast<arp::ui::Role>(role));
        m_context.setSession(session, SessionOrigin::Taskbar);
        m_log.append(MessageLevel::Info, m_product.title,
                     StudioUi::tr("任务栏登录：%1").arg(userName));
        return;
    }
    if (m_context.sessionOrigin() == SessionOrigin::Taskbar) {
        m_context.setSession(arp::ui::Session(), SessionOrigin::None);
        m_log.append(MessageLevel::Info, m_product.title,
                     StudioUi::tr("任务栏已注销，%1转为只读").arg(m_product.title));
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
