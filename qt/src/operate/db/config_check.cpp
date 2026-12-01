#include "arp/db/database.h"

#include "arp/core/cli.h"

#include <QCoreApplication>
#include <QStringList>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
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

bool checkIncompleteApiRejected(const QString &probePath) {
    QString path = QDir::temp().filePath(QStringLiteral("arp-db-incomplete.ini"));
    if (!writeIni(path, probePath)) {
        return report("无法写入临时配置");
    }
    qputenv("ARP_DB_PROBE_MODE", QByteArray("incomplete"));
    arp::db::Database db;
    QString error;
    const bool loaded = db.loadFromIni(path, &error);
    qunsetenv("ARP_DB_PROBE_MODE");
    QFile::remove(path);
    if (loaded) {
        return report("接口表不完整的驱动不应加载成功");
    }
    if (!error.contains(QStringLiteral("不完整"))) {
        return report(error);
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

arp::db::DatabaseConfig probeConfig(const QString &library) {
    arp::db::DatabaseConfig config;
    config.driver = QStringLiteral("mysql");
    config.library = library;
    config.port = 0;
    config.passwordEnv = QStringLiteral("ARP_DB_PASSWORD");
    return config;
}

/* 按配置对象装载：不经文件，规则同配置文件（坏配置拒绝），口令仍只在打开时从环境变量读。 */
bool checkLoadFromConfig(const QString &probePath) {
    arp::db::DatabaseConfig config = probeConfig(probePath);
    config.host = QStringLiteral("probe-host");
    config.port = 1521;
    config.database = QStringLiteral("probe-db");
    config.user = QStringLiteral("probe-user");
    qunsetenv("ARP_DB_PASSWORD");
    qputenv("ARP_DB_PROBE_MODE", QByteArray("ready"));
    arp::db::Database db;
    QString error;
    const bool loaded = db.loadFromConfig(config, QString(), &error);
    const bool opened = loaded && db.open(&error);
    qunsetenv("ARP_DB_PROBE_MODE");
    if (!loaded) {
        return report(QStringLiteral("按配置对象装载失败：") + error);
    }
    if (db.driver() != config.driver || db.libraryName() != probePath || db.host() != config.host
        || db.port() != 1521 || db.databaseName() != config.database || db.user() != config.user
        || db.passwordEnv() != config.passwordEnv
        || db.libraryPath() != QFileInfo(probePath).absoluteFilePath()) {
        return report("按配置对象装载后各项与配置不一致");
    }
    if (opened || !error.contains(QStringLiteral("未设置环境变量"))) {
        return report(QStringLiteral("按配置对象装载后口令应只从环境变量读：") + error);
    }
    arp::db::DatabaseConfig bad = probeConfig(QString());
    if (db.loadFromConfig(bad, QString(), &error) || !error.contains(QStringLiteral("library"))) {
        return report(QStringLiteral("library 为空的配置对象应被拒绝：") + error);
    }
    bad = probeConfig(probePath);
    bad.passwordEnv = QStringLiteral("1BAD-NAME");
    if (db.loadFromConfig(bad, QString(), &error) || !error.contains(QStringLiteral("password_env"))) {
        return report(QStringLiteral("不合法的口令环境变量名应被拒绝：") + error);
    }
    bad = probeConfig(probePath);
    bad.port = 70000;
    if (db.loadFromConfig(bad, QString(), &error) || !error.contains(QStringLiteral("端口"))) {
        return report(QStringLiteral("越界的端口应被拒绝：") + error);
    }
    if (db.libraryPath() != QFileInfo(probePath).absoluteFilePath()) {
        return report("坏配置被拒绝后不应替换当前会话");
    }
    return true;
}

/* 相对路径的驱动库加库目录：配置对象和配置文件两种装载都按库目录解析，libraryPath 是绝对路径，
 * 另一条连接拿它（不带库目录）也装得上。 */
bool checkRelativeLibrary(const QString &probePath) {
    const QFileInfo probe(probePath);
    const QString relative = probe.fileName();
    const QString directory = probe.absolutePath();
    QTemporaryDir dir;
    if (!dir.isValid()) {
        return report("无法建立临时目录");
    }
    const QString iniPath = QDir(dir.path()).filePath(QStringLiteral("relative.ini"));
    if (!writeIni(iniPath, relative)) {
        return report("无法写入临时配置");
    }
    qputenv("ARP_DB_PROBE_MODE", QByteArray("ready"));
    arp::db::Database fromObject;
    arp::db::Database fromIni;
    arp::db::Database copy;
    QString error;
    bool ok = fromObject.loadFromConfig(probeConfig(relative), directory, &error)
              && fromIni.loadFromIni(iniPath, directory, &error);
    arp::db::DatabaseConfig copied = probeConfig(fromIni.libraryPath());
    ok = ok && copy.loadFromConfig(copied, QString(), &error);
    qunsetenv("ARP_DB_PROBE_MODE");
    if (!ok) {
        return report(QStringLiteral("相对路径库加库目录装载失败：") + error);
    }
    const QString expected = probe.absoluteFilePath();
    if (fromObject.libraryName() != relative || fromIni.libraryName() != relative
        || fromObject.libraryPath() != expected || fromIni.libraryPath() != expected
        || copy.libraryPath() != expected) {
        return report(QStringLiteral("解析后的驱动库路径不对：%1 / %2").arg(fromIni.libraryPath(), expected));
    }
    if (fromObject.loadFromConfig(probeConfig(relative), QDir(dir.path()).filePath(QStringLiteral("none")),
                                  &error)
        || !error.contains(QStringLiteral("库目录不存在"))) {
        return report(QStringLiteral("库目录不存在时应被拒绝：") + error);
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
        || !checkIncompleteApiRejected(probePath)
        || !checkPasswordComesFromEnv(probePath) || !checkFailedReloadKeepsSession(probePath)
        || !checkLoadFromConfig(probePath) || !checkRelativeLibrary(probePath)) {
        return 1;
    }
    std::printf("arp_db_config_check ok\n");
    return 0;
}
