#ifndef ARP_STUDIO_STUDIO_APP_H
#define ARP_STUDIO_STUDIO_APP_H

#include "arp/studio/export.h"

#include "arp/studio/message_log.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"

#include <QObject>
#include <QString>

#include <functional>
#include <memory>

namespace arp {
namespace db {
class Database;
}
namespace ui {
class LoginDialog;
class SessionSubscriber;
class UserDirectory;
}  // namespace ui
}  // namespace arp

namespace arp {
namespace studio {

class StudioWindow;

/* 用这套外框的程序：组态工具 arp_studio、系统维护 arp_maint（docs/ui/studio-frame.md 第 1 节）。 */
struct StudioProduct {
    // 窗口标题、关于框和信息输出里的程序名，如「组态工具」「系统维护」。
    QString title;
    // 可执行文件名，关于框里用。
    QString program;
    // 关于框里的一句说明。
    QString summary;
    // 注册这个程序的导航分区和页（各模块库的 registerStudio）。
    std::function<void(StudioRegistry *)> registerModules;
    // 只给维护角色用（系统维护）：别的角色登录不进来，任务栏送来的别的角色的登录不算，
    // 没有维护角色登录时配置导航不能用、不开页。
    bool maintenanceOnly = false;
};

/*
 * 外框程序的装配：配置库缓存、信息输出、环境、注册表、外框和登录。main、自检、截图共用，
 * 组态工具和系统维护两个程序按 StudioProduct 区分。各模块的注册函数由 product.registerModules
 * 显式调用，不靠探测头文件。
 * 身份有两个来源：任务栏的登录共享通道（启动时就订阅），以及「文件→登录」本程序自己的登录框。
 */
class ARP_STUDIO_CORE_EXPORT StudioApp : public QObject {
    Q_OBJECT
public:
    explicit StudioApp(const StudioProduct &product, QObject *parent = nullptr);
    ~StudioApp() override;

    /* 按 ini 打开配置库并读入缓存。失败时缓存保持为空。 */
    bool openDatabase(const QString &iniPath, QString *error);
    /* 定位数据库驱动库 name（如 arp_db_mysql）：优先程序同目录（安装布局 bin/），其次构建树的
     * ../operate/ 目录；找到时返回文件路径，找不到时返回库名交给系统加载器搜索。 */
    static QString findDriverLibrary(const QString &name);
    /* 未给 --db-config 时自动接入本地可写示例 SQLite 配置库（首次自动建表并写入合成数据）。
     * directory 为空时使用系统用户数据目录（arp3000/sample.sqlite）；测试可传入临时目录隔离。
     * seedExtras（可选）用于在打开库后补充写入示例画面等上层数据。 */
    bool openSampleDatabase(
        QString *error,
        const QString &directory = QString(),
        const std::function<bool(arp::db::Database *, QString *)> &seedExtras =
            std::function<bool(arp::db::Database *, QString *)>());
    /* 没有配置库时装入内存合成数据（不写库，供离线自检、截图或退回模式用）。 */
    bool loadFixture(QString *error);
    QString databaseConfigPath() const;
    bool isSampleDatabase() const;
    void registerModules();
    StudioWindow *createWindow();

    /* 订阅任务栏的登录共享通道。channel 为空用缺省通道名。 */
    void startSessionChannel(const QString &channel);
    /* 等任务栏的登录状态送到（waitMs）后仍未登录，就弹出登录框；取消则保持只读。 */
    void askLoginWithoutSession(int waitMs);
    bool login(const QString &userName, const QString &password, QString *error);
    void logout();

    const StudioProduct &product() const;
    StudioStore *store();
    MessageLog *messages();
    StudioContext *context();
    StudioRegistry *registry();
    StudioWindow *window() const;
    arp::ui::UserDirectory *userDirectory();

private slots:
    void onDatabaseAboutToChange();
    void onDatabaseChanged(arp::db::Database *database);
    void onLoginRequested();
    void onTaskbarSession(bool loggedIn, const QString &userName, int role);

private:
    /* 没有维护角色登录时（只给维护角色用的程序）关掉全部页，配置导航不能用。 */
    void applyAccess();

    StudioProduct m_product;
    std::unique_ptr<arp::db::Database> m_database;
    QString m_dbConfigPath;
    bool m_sampleDatabase;
    StudioStore m_store;
    MessageLog m_log;
    StudioContext m_context;
    StudioRegistry m_registry;
    std::unique_ptr<arp::ui::UserDirectory> m_directory;
    std::unique_ptr<StudioWindow> m_window;
    arp::ui::LoginDialog *m_login;
    arp::ui::SessionSubscriber *m_subscriber;
};

}  // namespace studio
}  // namespace arp

#endif
