#ifndef ARP_DB_H
#define ARP_DB_H

/*
 * arp_db 的公开 C++11 包装，只依赖 Qt 5 Core。
 * 从 ini 读取 driver、library、host、port、database、user、password_env，
 * 用 QLibrary 加载 library 指定的模块并调用 arp_db_create(1)。
 * 找不到库、缺少符号或版本不符时直接返回错误，不改试其他库。
 * driver 只作为配置记录，不参与选择库。
 * 再次 loadFromIni 只有在新库加载成功后才替换当前会话。
 * 口令在 open 时从 password_env 命名的环境变量读取，不写入口令值。
 * 调用 open 之前需要已经创建 QCoreApplication。
 * 本类不是线程安全的。
 */

#include "arp_db_api.h"

#include <QtGlobal>
#include <QString>

#if defined(ARP_DB_BUILDING)
#  define ARP_DB_CPP_EXPORT Q_DECL_EXPORT
#else
#  define ARP_DB_CPP_EXPORT Q_DECL_IMPORT
#endif

namespace arp {

class ARP_DB_CPP_EXPORT Db {
public:
    Db();
    ~Db();

    bool loadFromIni(const QString &iniPath, QString *errorMessage);
    bool loadFromIni(const QString &iniPath,
                     const QString &libraryDir,
                     QString *errorMessage);

    bool open(QString *errorMessage);
    void close();
    bool isOpen() const;

    bool exec(const QString &sql, QString *errorMessage);
    bool query(const QString &sql,
               ArpDbRowCallback callback,
               void *userData,
               QString *errorMessage);

    QString driver() const;
    QString libraryName() const;
    QString host() const;
    int port() const;
    QString databaseName() const;
    QString user() const;
    QString passwordEnv() const;

private:
    Db(const Db &);
    Db &operator=(const Db &);

    struct Data;
    Data *d;
};

}

#endif
