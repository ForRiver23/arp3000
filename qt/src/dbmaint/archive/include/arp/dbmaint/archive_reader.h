#ifndef ARP_DBMAINT_ARCHIVE_READER_H
#define ARP_DBMAINT_ARCHIVE_READER_H

#include "arp/dbmaint/archive_export.h"

#include "arp/db/database.h"
#include "arp/dbmaint/archive_types.h"

#include <QString>

namespace arp {
namespace dbmaint {

/* 逐表逐行接收文件内容。任何一个返回 false 都让读取停下并报错（错误原因写进 errorMessage）。 */
class ARP_DBMAINT_ARCHIVE_EXPORT ArchiveTableVisitor {
public:
    virtual ~ArchiveTableVisitor() {}
    virtual bool beginTable(const ArchiveTableInfo &table, QString *errorMessage) = 0;
    virtual bool row(const DbRow &row, QString *errorMessage) = 0;
    /* 本表的行数和校验和已核对过才会调用。 */
    virtual bool endTable(const ArchiveTableInfo &table, QString *errorMessage) = 0;
};

/*
 * 读备份文件或数据包。open 只读文件头、文件尾和清单，不解压数据；
 * verify 完整读一遍，核对整文件和每张表的 SHA-256 与行数；
 * read 把内容逐表逐行交给 visitor，同时核对每张表，校验不过就报错（调用方在事务里时整体回滚）。
 */
class ARP_DBMAINT_ARCHIVE_EXPORT ArchiveReader {
public:
    bool open(const QString &path, QString *errorMessage);
    const ArchiveManifest &manifest() const;
    QString path() const;

    bool verify(ArchiveProgress *progress, QString *errorMessage);
    bool read(ArchiveTableVisitor *visitor, ArchiveProgress *progress, QString *errorMessage);

private:
    QString m_path;
    qint64 m_manifestOffset = 0;
    qint64 m_trailerOffset = 0;
    QByteArray m_fileSha;
    ArchiveManifest m_manifest;
};

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_ARCHIVE_READER_H
