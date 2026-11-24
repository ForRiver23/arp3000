#include "arp/dbmaint/archive_reader.h"

#include "archive_format.h"
#include "arp/dbmaint/table_titles.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonDocument>
#include <QJsonParseError>

namespace arp {
namespace dbmaint {

namespace {

bool fail(QString *errorMessage, const QString &text) {
    if (errorMessage != nullptr) {
        *errorMessage = text;
    }
    return false;
}

QString damaged(const QString &what) {
    return QString::fromUtf8("文件已损坏或不完整：%1").arg(what);
}

/* 读一个块：类型和解压后的原文。 */
bool readBlock(QFile *file, QByteArray *type, QByteArray *raw, QString *errorMessage) {
    const QByteArray head = file->read(format::kBlockHeaderSize);
    if (head.size() != format::kBlockHeaderSize) {
        return fail(errorMessage, damaged(QString::fromUtf8("块头不完整")));
    }
    *type = head.left(4);
    const quint32 rawSize = format::readU32(head.constData() + 4);
    const quint32 storedSize = format::readU32(head.constData() + 8);
    if (rawSize > format::kMaxBlockBytes || storedSize > format::kMaxBlockBytes) {
        return fail(errorMessage, damaged(QString::fromUtf8("块长度超出范围")));
    }
    const QByteArray stored = file->read(static_cast<qint64>(storedSize));
    if (stored.size() != static_cast<int>(storedSize)) {
        return fail(errorMessage, damaged(QString::fromUtf8("块内容不完整")));
    }
    /* qUncompress 按载荷前 4 字节大端长度分配内存；先核对它与块头 rawSize 一致，防止解压炸弹。 */
    if (stored.size() < 4) {
        return fail(errorMessage, damaged(QString::fromUtf8("块压缩数据不完整")));
    }
    const unsigned char *prefix = reinterpret_cast<const unsigned char *>(stored.constData());
    const quint32 declaredSize = (static_cast<quint32>(prefix[0]) << 24)
                                 | (static_cast<quint32>(prefix[1]) << 16)
                                 | (static_cast<quint32>(prefix[2]) << 8)
                                 | static_cast<quint32>(prefix[3]);
    if (declaredSize != rawSize) {
        return fail(errorMessage, damaged(QString::fromUtf8("块解压长度与块头不符")));
    }
    *raw = qUncompress(stored);
    if (raw->size() != static_cast<int>(rawSize)) {
        return fail(errorMessage, damaged(QString::fromUtf8("块解压失败")));
    }
    return true;
}

bool parseJson(const QByteArray &raw, QJsonObject *json, QString *errorMessage) {
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return fail(errorMessage, damaged(QString::fromUtf8("说明块无法解析")));
    }
    *json = doc.object();
    return true;
}

}  // namespace

const ArchiveManifest &ArchiveReader::manifest() const {
    return m_manifest;
}

QString ArchiveReader::path() const {
    return m_path;
}

bool ArchiveReader::open(const QString &path, QString *errorMessage) {
    m_path = path;
    m_manifest = ArchiveManifest();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(errorMessage, QString::fromUtf8("无法读取文件: %1").arg(file.errorString()));
    }
    const qint64 size = file.size();
    if (size < format::kHeaderSize + format::kTrailerSize) {
        return fail(errorMessage, QString::fromUtf8("不是备份文件或数据包，或文件不完整"));
    }
    const QByteArray head = file.read(format::kHeaderSize);
    if (head.left(format::kMagicSize) != QByteArray(format::kFileMagic, format::kMagicSize)) {
        return fail(errorMessage, QString::fromUtf8("不是备份文件或数据包"));
    }
    if (format::readU32(head.constData() + format::kMagicSize) != format::kFormatVersion) {
        return fail(errorMessage, QString::fromUtf8("文件格式版本不认识，需要更新程序"));
    }
    m_trailerOffset = size - format::kTrailerSize;
    file.seek(m_trailerOffset);
    const QByteArray trailer = file.read(format::kTrailerSize);
    if (trailer.left(format::kMagicSize) != QByteArray(format::kTrailerMagic, format::kMagicSize)) {
        return fail(errorMessage, damaged(QString::fromUtf8("缺少文件尾")));
    }
    m_manifestOffset = static_cast<qint64>(format::readU64(trailer.constData() + format::kMagicSize));
    m_fileSha = trailer.mid(16, 32);
    if (m_manifestOffset < format::kHeaderSize || m_manifestOffset >= m_trailerOffset) {
        return fail(errorMessage, damaged(QString::fromUtf8("清单位置不对")));
    }
    file.seek(m_manifestOffset);
    QByteArray type;
    QByteArray raw;
    QJsonObject json;
    if (!readBlock(&file, &type, &raw, errorMessage) || !parseJson(raw, &json, errorMessage)) {
        return false;
    }
    if (type != QByteArray(format::kBlockManifest, 4) || file.pos() != m_trailerOffset) {
        return fail(errorMessage, damaged(QString::fromUtf8("清单块不对")));
    }
    return format::manifestFromJson(json, &m_manifest, errorMessage);
}

bool ArchiveReader::verify(ArchiveProgress *progress, QString *errorMessage) {
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(errorMessage, QString::fromUtf8("无法读取文件: %1").arg(file.errorString()));
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 left = m_trailerOffset;
    while (left > 0) {
        const QByteArray chunk = file.read(qMin<qint64>(left, 4 * 1024 * 1024));
        if (chunk.isEmpty()) {
            return fail(errorMessage, damaged(QString::fromUtf8("读文件中断")));
        }
        hash.addData(chunk);
        left -= chunk.size();
        if (progress != nullptr && progress->cancelled()) {
            return fail(errorMessage, QString::fromUtf8("已取消"));
        }
    }
    if (hash.result() != m_fileSha) {
        /* 整文件校验不过时再逐表读一遍，好指出是哪张表坏了。 */
        QString detail;
        if (!read(nullptr, progress, &detail)) {
            return fail(errorMessage, detail);
        }
        return fail(errorMessage, damaged(QString::fromUtf8("整文件校验和不符")));
    }
    return read(nullptr, progress, errorMessage);
}

bool ArchiveReader::read(ArchiveTableVisitor *visitor, ArchiveProgress *progress, QString *errorMessage) {
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(errorMessage, QString::fromUtf8("无法读取文件: %1").arg(file.errorString()));
    }
    file.seek(format::kHeaderSize);
    const qint64 total = m_manifest.totalRows();
    qint64 done = 0;
    int tableIndex = 0;
    bool inTable = false;
    ArchiveTableInfo table;
    QCryptographicHash tableHash(QCryptographicHash::Sha256);
    qint64 tableRows = 0;
    while (file.pos() < m_manifestOffset) {
        QByteArray type;
        QByteArray raw;
        if (!readBlock(&file, &type, &raw, errorMessage)) {
            /* 坏在某张表的数据里时指出是哪张表。 */
            const QString where = inTable ? table.name
                                          : (tableIndex < m_manifest.tables.size() ? m_manifest.tables.at(tableIndex).name
                                                                                   : QString());
            return where.isEmpty() ? false : fail(errorMessage, damaged(QString::fromUtf8("%1的数据").arg(tableTitle(where))));
        }
        if (type == QByteArray(format::kBlockHead, 4)) {
            continue;
        }
        if (type == QByteArray(format::kBlockTable, 4)) {
            QJsonObject json;
            if (inTable || !parseJson(raw, &json, errorMessage)) {
                return inTable ? fail(errorMessage, damaged(QString::fromUtf8("表块次序不对"))) : false;
            }
            const ArchiveTableInfo begun = format::tableFromJson(json);
            if (tableIndex >= m_manifest.tables.size() ||
                m_manifest.tables.at(tableIndex).name != begun.name ||
                !(m_manifest.tables.at(tableIndex).columns == begun.columns)) {
                return fail(errorMessage, damaged(QString::fromUtf8("%1与清单不一致").arg(tableTitle(begun.name))));
            }
            table = m_manifest.tables.at(tableIndex);
            inTable = true;
            tableHash.reset();
            tableRows = 0;
            if (visitor != nullptr && !visitor->beginTable(table, errorMessage)) {
                return false;
            }
            continue;
        }
        if (type == QByteArray(format::kBlockRows, 4)) {
            if (!inTable) {
                return fail(errorMessage, damaged(QString::fromUtf8("行块不在表里")));
            }
            tableHash.addData(raw);
            int offset = 0;
            DbRow row;
            while (offset < raw.size()) {
                if (!format::takeRow(raw, &offset, table.columns.size(), &row)) {
                    return fail(errorMessage, damaged(QString::fromUtf8("%1的行数据无法解开").arg(tableTitle(table.name))));
                }
                ++tableRows;
                ++done;
                if (visitor != nullptr && !visitor->row(row, errorMessage)) {
                    return false;
                }
            }
            if (progress != nullptr) {
                if (progress->cancelled()) {
                    return fail(errorMessage, QString::fromUtf8("已取消"));
                }
                progress->report(done, total, tableTitle(table.name));
            }
            continue;
        }
        if (type == QByteArray(format::kBlockTableEnd, 4)) {
            if (!inTable) {
                return fail(errorMessage, damaged(QString::fromUtf8("表尾块次序不对")));
            }
            const QString sha = QString::fromLatin1(tableHash.result().toHex());
            if (tableRows != table.rows || sha != table.sha256) {
                return fail(errorMessage, damaged(QString::fromUtf8("%1的数据校验不符").arg(tableTitle(table.name))));
            }
            inTable = false;
            ++tableIndex;
            if (visitor != nullptr && !visitor->endTable(table, errorMessage)) {
                return false;
            }
            continue;
        }
        return fail(errorMessage, damaged(QString::fromUtf8("块类型不认识")));
    }
    if (inTable || tableIndex != m_manifest.tables.size() || file.pos() != m_manifestOffset) {
        return fail(errorMessage, damaged(QString::fromUtf8("表的个数与清单不一致")));
    }
    return true;
}

}  // namespace dbmaint
}  // namespace arp
