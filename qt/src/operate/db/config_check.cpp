#include "arp_db.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QtGlobal>

#include <cstdio>

namespace {

bool report(const QString &message) {
    std::fprintf(stderr, "%s\n", qPrintable(message));
    return false;
}

bool mentionsOtherDriver(const QString &text) {
    if (text.contains(QLatin1String("arp_db_mysql"))) {
        return true;
    }
    if (text.contains(QLatin1String("arp_db_oracle"))) {
        return true;
    }
    if (text.contains(QLatin1String("arp_db_dameng"))) {
        return true;
    }
    if (text.contains(QLatin1String("QMYSQL"))) {
        return true;
    }
    if (text.contains(QLatin1String("QOCI"))) {
        return true;
    }
    if (text.contains(QLatin1String("QODBC"))) {
        return true;
    }
    return false;
}

bool checkExample(const QString &iniPath) {
    arp::ArpDbConfig config;
    QString error;
    if (!arp::ArpDb::loadConfig(iniPath, &config, &error)) {
        return report(error);
    }
    if (config.driver != QLatin1String("mysql") || config.library != QLatin1String("arp_db_mysql")) {
        return report("样例的 driver 或 library 与文件不一致");
    }
    if (!config.host.isEmpty() || !config.database.isEmpty() || !config.user.isEmpty() || config.port != 0) {
        return report("样例不应填写主机、库名、用户或端口");
    }
    if (config.passwordEnv != QLatin1String("ARP_DB_PASSWORD")) {
        return report("样例的 password_env 不是 ARP_DB_PASSWORD");
    }

    QFile file(iniPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return report("无法再次读取样例");
    }
    QString text = QString::fromUtf8(file.readAll());
    if (text.contains(QLatin1String("password="))) {
        return report("样例文件不能出现口令项");
    }
    return true;
}

bool checkMissingFile() {
    arp::ArpDbConfig config;
    QString error;
    QString path = QDir::temp().filePath(QStringLiteral("arp-db-missing-config.ini"));
    QFile::remove(path);
    if (arp::ArpDb::loadConfig(path, &config, &error)) {
        return report("缺少配置文件时不应成功");
    }
    if (!error.contains(QStringLiteral("找不到数据库配置"))) {
        return report(error);
    }
    return true;
}

bool checkInlinePasswordRejected() {
    QString path = QDir::temp().filePath(QStringLiteral("arp-db-inline-password.ini"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return report("无法写入临时配置");
    }
    QByteArray body = "driver=mysql\nlibrary=probe\nhost=\nport=0\ndatabase=\nuser=\n"
                      "password_env=ARP_DB_PASSWORD\npassword=\n";
    file.write(body);
    file.close();

    arp::ArpDbConfig config;
    QString error;
    bool loaded = arp::ArpDb::loadConfig(path, &config, &error);
    QFile::remove(path);
    if (loaded) {
        return report("写入口令项的配置不应被接受");
    }
    if (!error.contains(QStringLiteral("不能写口令"))) {
        return report(error);
    }
    return true;
}

bool checkMissingLibrary(const QString &iniPath) {
    arp::ArpDbConfig config;
    QString error;
    if (!arp::ArpDb::loadConfig(iniPath, &config, &error)) {
        return report(error);
    }
    config.library = QStringLiteral("arp_db_missing_no_fallback");
    arp::ArpDb db;
    if (db.open(config, &error)) {
        return report("不存在的驱动库不应打开成功");
    }
    if (!error.contains(config.library) || !error.contains(QStringLiteral("找不到驱动库"))) {
        return report(error);
    }
    if (mentionsOtherDriver(error)) {
        return report(QString("失败时不应改试其他驱动：%1").arg(error));
    }
    if (db.isOpen()) {
        return report("失败后不应保持打开");
    }
    return true;
}

bool checkVersionMismatch(const QString &iniPath, const QString &probePath) {
    arp::ArpDbConfig config;
    QString error;
    if (!arp::ArpDb::loadConfig(iniPath, &config, &error)) {
        return report(error);
    }
    config.library = probePath;
    qputenv("ARP_DB_PROBE_MODE", QByteArray("mismatch"));
    arp::ArpDb db;
    bool opened = db.open(config, &error);
    qunsetenv("ARP_DB_PROBE_MODE");
    if (opened) {
        return report("错误版本的驱动不应打开成功");
    }
    if (!error.contains(QStringLiteral("版本不符"))) {
        return report(error);
    }
    if (error.contains(QStringLiteral("不应被调用")) || mentionsOtherDriver(error)) {
        return report(QString("版本不符时不应继续调用或改试其他驱动：%1").arg(error));
    }
    return true;
}

bool checkPasswordComesFromEnv(const QString &iniPath, const QString &probePath) {
    arp::ArpDbConfig config;
    QString error;
    if (!arp::ArpDb::loadConfig(iniPath, &config, &error)) {
        return report(error);
    }
    config.library = probePath;
    qunsetenv("ARP_DB_PASSWORD");
    qputenv("ARP_DB_PROBE_MODE", QByteArray("ready"));
    arp::ArpDb db;
    bool opened = db.open(config, &error);
    qunsetenv("ARP_DB_PROBE_MODE");
    if (opened) {
        return report("未设置口令环境变量时不应打开");
    }
    if (!error.contains(QStringLiteral("未设置口令环境变量")) || !error.contains(config.passwordEnv)) {
        return report(error);
    }
    if (error.contains(QStringLiteral("不应被调用"))) {
        return report("尚未取得口令时不应进入驱动的打开函数");
    }
    return true;
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    if (argc < 3) {
        std::fprintf(stderr, "用法: arp_db_config_check <ini> <probe>\n");
        return 1;
    }
    QString iniPath = QString::fromLocal8Bit(argv[1]);
    QString probePath = QString::fromLocal8Bit(argv[2]);
    if (!checkExample(iniPath) || !checkMissingFile() || !checkInlinePasswordRejected()
        || !checkMissingLibrary(iniPath) || !checkVersionMismatch(iniPath, probePath)
        || !checkPasswordComesFromEnv(iniPath, probePath)) {
        return 1;
    }
    std::printf("arp_db_config_check ok\n");
    return 0;
}
