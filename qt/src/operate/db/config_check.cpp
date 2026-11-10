#include "arp/db/database.h"

#include "arp/core/cli.h"

#include <QCoreApplication>
#include <QStringList>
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

bool writeIni(const QString &path, const QString &library) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    QByteArray body = "driver=mysql\nlibrary=";
    body += library.toUtf8();
    body += "\nhost=\nport=0\ndatabase=\nuser=\npassword_env=ARP_DB_PASSWORD\n";
    file.write(body);
    file.close();
    return true;
}

bool checkExample(const QString &iniPath) {
    arp::db::DatabaseConfig config;
    QString error;
    if (!arp::db::Database::loadConfig(iniPath, &config, &error)) {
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
    arp::db::DatabaseConfig config;
    QString error;
    QString path = QDir::temp().filePath(QStringLiteral("arp-db-missing-config.ini"));
    QFile::remove(path);
    if (arp::db::Database::loadConfig(path, &config, &error)) {
        return report("缺少配置文件时不应成功");
    }
    if (!error.contains(QStringLiteral("无法读取配置文件"))) {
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

    arp::db::DatabaseConfig config;
    QString error;
    bool loaded = arp::db::Database::loadConfig(path, &config, &error);
    QFile::remove(path);
    if (loaded) {
        return report("写入口令项的配置不应被接受");
    }
    if (!error.contains(QStringLiteral("不能写口令"))) {
        return report(error);
    }
    return true;
}

bool checkMissingLibrary() {
    QString path = QDir::temp().filePath(QStringLiteral("arp-db-missing-library.ini"));
    const QString library = QStringLiteral("arp_db_missing_no_fallback");
    if (!writeIni(path, library)) {
        return report("无法写入临时配置");
    }
    arp::db::Database db;
    QString error;
    const bool loaded = db.loadFromIni(path, &error);
    QFile::remove(path);
    if (loaded) {
        return report("不存在的驱动库不应加载成功");
    }
    if (!error.contains(library) || !error.contains(QStringLiteral("加载库失败"))) {
        return report(error);
    }
    if (mentionsOtherDriver(error)) {
        return report(QString("失败时不应改试其他驱动：%1").arg(error));
    }
    if (db.isOpen() || !db.libraryName().isEmpty()) {
        return report("失败后不应留下会话");
    }
    return true;
}

bool checkVersionMismatch(const QString &probePath) {
    QString path = QDir::temp().filePath(QStringLiteral("arp-db-version.ini"));
    if (!writeIni(path, probePath)) {
        return report("无法写入临时配置");
    }
    qputenv("ARP_DB_PROBE_MODE", QByteArray("mismatch"));
    arp::db::Database db;
    QString error;
    const bool loaded = db.loadFromIni(path, &error);
    qunsetenv("ARP_DB_PROBE_MODE");
    QFile::remove(path);
    if (loaded) {
        return report("错误版本的驱动不应加载成功");
    }
    if (!error.contains(QStringLiteral("拒绝接口版本"))) {
        return report(error);
    }
    if (error.contains(QStringLiteral("不应被调用")) || mentionsOtherDriver(error)) {
        return report(QString("版本不符时不应继续调用或改试其他驱动：%1").arg(error));
    }
    return true;
}

bool checkPasswordComesFromEnv(const QString &probePath) {
    QString path = QDir::temp().filePath(QStringLiteral("arp-db-password-env.ini"));
    if (!writeIni(path, probePath)) {
        return report("无法写入临时配置");
    }
    qunsetenv("ARP_DB_PASSWORD");
    qputenv("ARP_DB_PROBE_MODE", QByteArray("ready"));
    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(path, &error)) {
        qunsetenv("ARP_DB_PROBE_MODE");
        QFile::remove(path);
        return report(error);
    }
    const bool opened = db.open(&error);
    qunsetenv("ARP_DB_PROBE_MODE");
    QFile::remove(path);
    if (opened) {
        return report("未设置口令环境变量时不应打开");
    }
    if (!error.contains(QStringLiteral("未设置环境变量")) || !error.contains(db.passwordEnv())) {
        return report(error);
    }
    if (error.contains(QStringLiteral("不应被调用"))) {
        return report("尚未取得口令时不应进入驱动的打开函数");
    }
    return true;
}

bool checkFailedReloadKeepsSession(const QString &probePath) {
    QString path = QDir::temp().filePath(QStringLiteral("arp-db-keep-session.ini"));
    if (!writeIni(path, probePath)) {
        return report("无法写入临时配置");
    }
    qputenv("ARP_DB_PROBE_MODE", QByteArray("ready"));
    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(path, &error)) {
        qunsetenv("ARP_DB_PROBE_MODE");
        QFile::remove(path);
        return report(error);
    }
    const QString driver = db.driver();
    const QString library = db.libraryName();
    QString missingPath = QDir::temp().filePath(QStringLiteral("arp-db-keep-session-missing.ini"));
    if (!writeIni(missingPath, QStringLiteral("arp_db_missing_no_fallback"))) {
        qunsetenv("ARP_DB_PROBE_MODE");
        QFile::remove(path);
        return report("无法写入临时配置");
    }
    const bool reloaded = db.loadFromIni(missingPath, &error);
    qunsetenv("ARP_DB_PROBE_MODE");
    QFile::remove(path);
    QFile::remove(missingPath);
    if (reloaded) {
        return report("第二次加载不存在的库不应成功");
    }
    if (db.driver() != driver || db.libraryName() != library || db.isOpen()) {
        return report("新库加载失败时不应替换当前会话");
    }
    return true;
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    /* 选项由 arp_core 的 Cli 处理：--help、--version 输出到 stdout，用法错误返回 2。
     * 版本号取自统一版本来源（arp/core/version.h），这里不再写死。 */
    arp::core::Cli cli(std::string("arp_db_config_check"),
                       std::string("用法: arp_db_config_check <ini> <probe>"));
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() != 2) {
        std::fprintf(stderr, "arp_db_config_check: 需要两个参数 <ini> <probe>，用 --help 查看用法\n");
        return arp::core::kExitUsage;
    }
    /* 位置参数在选项之后，取命令行的最后两个。 */
    const QStringList args = QCoreApplication::arguments();
    const QString iniPath = args.at(args.size() - 2);
    const QString probePath = args.at(args.size() - 1);
    if (!checkExample(iniPath) || !checkMissingFile() || !checkInlinePasswordRejected()
        || !checkMissingLibrary() || !checkVersionMismatch(probePath)
        || !checkPasswordComesFromEnv(probePath) || !checkFailedReloadKeepsSession(probePath)) {
        return 1;
    }
    std::printf("arp_db_config_check ok\n");
    return 0;
}
