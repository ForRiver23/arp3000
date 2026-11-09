#include "arp_db.h"

#include <QCoreApplication>
#include <QTextStream>

#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    QTextStream err(stderr);
    out.setCodec("UTF-8");
    err.setCodec("UTF-8");

    if (argc != 2 && argc != 3) {
        err << QString::fromUtf8(u8"用法: arp_db_load_example <ini路径> [库目录]\n");
        err << QString::fromUtf8(u8"从 ini 读取连接参数，用 QLibrary 加载 library，再 open。\n");
        err << QString::fromUtf8(u8"口令只从 password_env 指定的环境变量读取。\n");
        err.flush();
        return 1;
    }

    const QString iniPath = QString::fromLocal8Bit(argv[1]);
    const QString libraryDir = (argc == 3) ? QString::fromLocal8Bit(argv[2]) : QString();

    arp::Db db;
    QString error;
    if (!db.loadFromIni(iniPath, libraryDir, &error)) {
        err << error << QLatin1Char('\n');
        err.flush();
        return 1;
    }

    out << QString::fromUtf8(u8"已加载 driver=%1 library=%2\n")
               .arg(db.driver())
               .arg(db.libraryName());
    out.flush();

    if (!db.open(&error)) {
        err << error << QLatin1Char('\n');
        err.flush();
        return 2;
    }

    out << QString::fromUtf8(u8"已打开 database=%1 port=%2\n")
               .arg(db.databaseName())
               .arg(QString::number(db.port()));
    out.flush();
    db.close();
    return 0;
}
