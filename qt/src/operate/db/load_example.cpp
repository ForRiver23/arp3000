#include "arp/db/database.h"

#include <QCoreApplication>
#include <QTextStream>

#include <cstdio>

/* 从 ini 加载驱动并 open。第二个参数是库目录，library 为相对名时拼在前面。 */
int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    QTextStream out(stdout);
    QTextStream err(stderr);
    out.setCodec("UTF-8");
    err.setCodec("UTF-8");
    (void)application;

    if (argc != 2 && argc != 3) {
        err << QString::fromUtf8("用法: arp_db_load_example <ini路径> [库目录]\n");
        err << QString::fromUtf8("从 ini 读取连接参数，用 QLibrary 加载 library，再 open。\n");
        err << QString::fromUtf8("口令只从 password_env 指定的环境变量读取。\n");
        err.flush();
        return 1;
    }

    /* 命令行参数用 QCoreApplication::arguments()，不用 argv 的本地编码。 */
    const QStringList args = QCoreApplication::arguments();
    const QString iniPath = args.at(1);
    QString libraryDir;
    if (argc == 3) {
        libraryDir = args.at(2);
    }

    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(iniPath, libraryDir, &error)) {
        err << error << QLatin1Char('\n');
        err.flush();
        return 1;
    }

    out << QString::fromUtf8("已加载 driver=%1 library=%2\n").arg(db.driver(), db.libraryName());
    out.flush();

    if (!db.open(&error)) {
        err << error << QLatin1Char('\n');
        err.flush();
        return 2;
    }

    out << QString::fromUtf8("已打开 database=%1 port=%2\n").arg(db.databaseName(), QString::number(db.port()));
    out.flush();
    db.close();
    return 0;
}
