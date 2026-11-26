#ifndef ARP_DBMAINT_ARCHIVE_WRITER_H
#define ARP_DBMAINT_ARCHIVE_WRITER_H

#include "arp/dbmaint/archive_export.h"

#include "arp/db/database.h"
#include "arp/dbmaint/archive_types.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QString>

namespace arp {
namespace dbmaint {

/*
 * 写备份文件或数据包。先写「路径.part」，finish 成功后才改名成目标路径；
 * 没有 finish（出错、取消、析构）时删掉 .part，不留下半个文件。
 * 用法：open → 每张表 beginTable、若干 writeRow、endTable → finish。
 */
class ARP_DBMAINT_ARCHIVE_EXPORT ArchiveWriter {
public:
    ArchiveWriter();
    ~ArchiveWriter();

    /* header 的 tables 不用填，写入时按表补上。formatVersion 由写入方定。 */
    bool open(const QString &path, const ArchiveManifest &header, QString *errorMessage);
    bool beginTable(const QString &name, const QStringList &columns, QString *errorMessage);
    /* 值的个数必须等于列数。 */
    bool writeRow(const DbRow &row, QString *errorMessage);
    bool endTable(QString *errorMessage);
    bool finish(QString *errorMessage);
    void abort();

    const ArchiveManifest &manifest() const;

private:
    ArchiveWriter(const ArchiveWriter &) = delete;
    ArchiveWriter &operator=(const ArchiveWriter &) = delete;

    bool writeBlock(const char *type, const QByteArray &raw, QString *errorMessage);
    bool writeBytes(const QByteArray &bytes, QString *errorMessage);
    bool flushRows(QString *errorMessage);

    QString m_path;
    QFile m_file;
    QCryptographicHash m_fileHash;
    QCryptographicHash m_tableHash;
    ArchiveManifest m_manifest;
    ArchiveTableInfo m_table;
    QByteArray m_rows;
    bool m_inTable;
    bool m_open;
};

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_ARCHIVE_WRITER_H
