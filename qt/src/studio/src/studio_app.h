#ifndef ARP_STUDIO_STUDIO_APP_H
#define ARP_STUDIO_STUDIO_APP_H

#include "arp/studio/message_log.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"

#include <QObject>
#include <QString>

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

/*
 * arp_studio 程序的装配：配置库缓存、信息输出、环境、注册表、外框和登录。main、自检、截图共用。
 * 各模块的注册函数在 registerModules() 里显式调用，不靠探测头文件。
 * 身份有两个来源：任务栏的登录共享通道（启动时就订阅），以及「文件→登录」本程序自己的登录框。
 */
class StudioApp : public QObject {
    Q_OBJECT
public:
    explicit StudioApp(QObject *parent = nullptr);
    ~StudioApp() override;

    /* 按 ini 打开配置库并读入缓存。失败时缓存保持为空。 */
    bool openDatabase(const QString &iniPath, QString *error);
    /* 没有配置库时装入合成数据（不写库）。 */
    bool loadFixture(QString *error);
    void registerModules();
    StudioWindow *createWindow();

    /* 订阅任务栏的登录共享通道。channel 为空用缺省通道名。 */
    void startSessionChannel(const QString &channel);
    /* 等任务栏的登录状态送到（waitMs）后仍未登录，就弹出登录框；取消则保持只读。 */
    void askLoginWithoutSession(int waitMs);
    bool login(const QString &userName, const QString &password, QString *error);
    void logout();

    StudioStore *store();
    MessageLog *messages();
    StudioContext *context();
    StudioRegistry *registry();
    StudioWindow *window() const;
    arp::ui::UserDirectory *userDirectory();

private slots:
    void onLoginRequested();
    void onTaskbarSession(bool loggedIn, const QString &userName, int role);

private:
    std::unique_ptr<arp::db::Database> m_database;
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
