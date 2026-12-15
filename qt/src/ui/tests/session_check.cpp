#include "arp/ui/session.h"
#include "arp/ui/session_channel.h"
#include "arp/ui/session_publisher.h"
#include "arp/ui/session_subscriber.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QString>
#include <QTextStream>
#include <QThread>

#include <functional>

namespace {

QTextStream &errorStream()
{
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

int failures = 0;

void expect(bool condition, const QString &what)
{
    if (!condition) {
        errorStream() << QStringLiteral("arp_ui_session_check: 失败 ") << what << QStringLiteral("\n");
        errorStream().flush();
        ++failures;
    }
}

/* 边处理事件边等条件成立，超时返回假。 */
bool waitUntil(const std::function<bool()> &condition, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (condition()) {
            return true;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
    return condition();
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    /* 通道名每次唯一，避免和同机其它运行冲突。 */
    const QString channel = QStringLiteral("arp_session_check_%1_%2")
                                .arg(QCoreApplication::applicationPid())
                                .arg(QDateTime::currentMSecsSinceEpoch());
    const int wait = 5000;

    arp::ui::Session user;
    user.begin(QStringLiteral("维护"), arp::ui::Role::Maintenance);

    arp::ui::SessionPublisher publisher;
    QString error;
    expect(publisher.listen(channel, &error), QStringLiteral("发布方监听：") + error);

    arp::ui::SessionPublisher duplicate;
    QString dupErr;
    expect(!duplicate.listen(channel, &dupErr) && !dupErr.isEmpty(),
           QStringLiteral("UI-29 同名活动通道禁止被第二个发布方抢占"));
    expect(!arp::ui::currentSystemUserName().contains(QChar(0xFFFD)),
           QStringLiteral("UI-29 系统用户名不含 UTF-8 替换乱码符"));

    arp::ui::SessionSubscriber first;
    arp::ui::SessionSubscriber second;
    first.setChannelName(channel);
    second.setChannelName(channel);
    first.start();
    second.start();
    expect(waitUntil([&]() { return publisher.clientCount() == 2; }, wait), "两个订阅方都连上");
    expect(!first.session().isLoggedIn() && !second.session().isLoggedIn(), "连上时收到未登录");

    publisher.publish(user);
    expect(waitUntil([&]() { return first.session().isLoggedIn() && second.session().isLoggedIn(); }, wait),
           "登录推给两个订阅方");
    expect(first.session().userName() == QStringLiteral("维护")
               && first.session().role() == arp::ui::Role::Maintenance,
           "订阅方拿到用户名与角色");

    publisher.publish(arp::ui::Session());
    expect(waitUntil([&]() { return !first.session().isLoggedIn() && !second.session().isLoggedIn(); }, wait),
           "注销推给两个订阅方");

    publisher.publish(user);
    expect(waitUntil([&]() { return first.session().isLoggedIn(); }, wait), "再次登录");
    publisher.close();
    expect(waitUntil([&]() { return !first.session().isLoggedIn() && !second.session().isLoggedIn(); }, wait),
           "发布方退出后订阅方变成未登录");

    /* 重启：同一通道名的新发布方，订阅方自动重连并收到当前状态。 */
    arp::ui::SessionPublisher restarted;
    expect(restarted.listen(channel, &error), QStringLiteral("重启发布方：") + error);
    expect(waitUntil([&]() { return restarted.clientCount() == 2; }, wait), "重启后两个订阅方自动重连");
    restarted.publish(user);
    expect(waitUntil([&]() { return first.session().isLoggedIn() && second.session().isLoggedIn(); }, wait),
           "重启后登录状态重新推给订阅方");

    first.stop();
    second.stop();
    restarted.close();

    if (failures != 0) {
        return 1;
    }
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_ui_session_check: 通过\n");
    out.flush();
    return 0;
}
