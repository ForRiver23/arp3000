#ifndef ARP_DBMAINT_ARCHIVE_FORMAT_H
#define ARP_DBMAINT_ARCHIVE_FORMAT_H

/*
 * 文件格式（多字节整数一律小端）：
 *   文件头 16 字节：魔数 "ARPDATA\n"、格式版本 uint32、保留 uint32（填 0）。
 *   块：类型 4 字节（HEAD、TABL、ROWS、TEND、MANI）、原文长度 uint32、存储长度 uint32、
 *       存储内容（qCompress 的输出，含它自带的 4 字节长度和 zlib 校验）。
 *   文件尾 48 字节：魔数 "ARPEND\n\0"、MANI 块在文件里的偏移 uint64、文件尾之前全部字节的 SHA-256。
 *   HEAD、TABL、TEND、MANI 的原文是 UTF-8 的 JSON；ROWS 的原文是若干行，每个值是
 *   类型 1 字节（0 NULL、1 文本、2 二进制）+ 长度 uint32 + 内容。一行不跨块。
 */

#include "arp/db/database.h"
#include "arp/dbmaint/archive_types.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>

namespace arp {
namespace dbmaint {
namespace format {

const char kFileMagic[] = "ARPDATA\n";
const char kTrailerMagic[] = "ARPEND\n";  // 加上结尾的 0 正好 8 字节
const int kMagicSize = 8;
const int kHeaderSize = 16;
const int kTrailerSize = 48;
const int kBlockHeaderSize = 12;
const quint32 kFormatVersion = 1;
/* ROWS 块原文攒到这么大就写出；单行更大时自成一块。 */
const int kRowsBlockBytes = 1024 * 1024;
/* 读文件时块的上限，防止坏文件让程序申请过大的内存。 */
const quint32 kMaxBlockBytes = 1024u * 1024u * 1024u;

const char kBlockHead[] = "HEAD";
const char kBlockTable[] = "TABL";
const char kBlockRows[] = "ROWS";
const char kBlockTableEnd[] = "TEND";
const char kBlockManifest[] = "MANI";

void appendU32(QByteArray *out, quint32 value);
void appendU64(QByteArray *out, quint64 value);
quint32 readU32(const char *data);
quint64 readU64(const char *data);

/* 一行编码后追加到 out。 */
void appendRow(QByteArray *out, const DbRow &row);
/* 从 raw 的 offset 处解一行（columnCount 个值），成功时 offset 移到下一行。 */
bool takeRow(const QByteArray &raw, int *offset, int columnCount, DbRow *row);

QJsonObject manifestToJson(const ArchiveManifest &manifest, bool withTables);
bool manifestFromJson(const QJsonObject &json, ArchiveManifest *manifest, QString *errorMessage);
QJsonObject tableToJson(const ArchiveTableInfo &table, bool withTotals);
ArchiveTableInfo tableFromJson(const QJsonObject &json);

}  // namespace format
}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_ARCHIVE_FORMAT_H
