#include "arp/dbmaint/archive_writer.h"

#include "archive_format.h"

#include <QFileInfo>
#include <QJsonDocument>

namespace arp {
namespace dbmaint {

namespace {

bool fail(QString *errorMessage, const QString &text) {
    if (errorMessage != nullptr) {
        *errorMessage = text;
    }
    return false;
}

QString partPath(const QString &path) {
    return path + QStringLiteral(".part");
}

}  // namespace

ArchiveWriter::ArchiveWriter()
    : m_fileHash(QCryptographicHash::Sha256),
      m_tableHash(QCryptographicHash::Sha256),
      m_inTable(false),
      m_open(false) {}

ArchiveWriter::~ArchiveWriter() {
    abort();
}

const ArchiveManifest &ArchiveWriter::manifest() const {
    return m_manifest;
}

bool ArchiveWriter::open(const QString &path, const ArchiveManifest &header, QString *errorMessage) {
    abort();
    if (path.trimmed().isEmpty()) {
        return fail(errorMessage, QString::fromUtf8("还没有选择文件"));
    }
    if (QFileInfo(path).isDir()) {
        return fail(errorMessage, QString::fromUtf8("所选路径是一个目录"));
    }
    m_path = path;
    m_file.setFileName(partPath(path));
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return fail(errorMessage, QString::fromUtf8("无法写入文件: %1").arg(m_file.errorString()));
    }
    m_open = true;
    m_fileHash.reset();
    m_manifest = header;
    m_manifest.tables.clear();
    QByteArray head(format::kFileMagic, format::kMagicSize);
    format::appendU32(&head, format::kFormatVersion);
    format::appendU32(&head, 0);
    const QByteArray json =
        QJsonDocument(format::manifestToJson(m_manifest, false)).toJson(QJsonDocument::Compact);
    return writeBytes(head, errorMessage) && writeBlock(format::kBlockHead, json, errorMessage);
}

bool ArchiveWriter::writeBytes(const QByteArray &bytes, QString *errorMessage) {
    if (m_file.write(bytes) != bytes.size()) {
        return fail(errorMessage, QString::fromUtf8("写文件失败: %1").arg(m_file.errorString()));
    }
    m_fileHash.addData(bytes);
    return true;
}

bool ArchiveWriter::writeBlock(const char *type, const QByteArray &raw, QString *errorMessage) {
    if (static_cast<quint64>(raw.size()) > format::kMaxBlockBytes) {
        return fail(errorMessage,
                    QString::fromUtf8("数据块超过单块上限（%1 字节）").arg(format::kMaxBlockBytes));
    }
    const QByteArray stored = qCompress(raw, 6);
    if (stored.isEmpty() || static_cast<quint64>(stored.size()) > format::kMaxBlockBytes) {
        return fail(errorMessage, QString::fromUtf8("数据块压缩失败或超过上限"));
    }
    QByteArray head(type, 4);
    format::appendU32(&head, static_cast<quint32>(raw.size()));
    format::appendU32(&head, static_cast<quint32>(stored.size()));
    return writeBytes(head, errorMessage) && writeBytes(stored, errorMessage);
}

bool ArchiveWriter::flushRows(QString *errorMessage) {
    if (m_rows.isEmpty()) {
        return true;
    }
    m_tableHash.addData(m_rows);
    const bool ok = writeBlock(format::kBlockRows, m_rows, errorMessage);
    m_rows.clear();
    return ok;
}

bool ArchiveWriter::beginTable(const QString &name, const QStringList &columns, QString *errorMessage) {
    if (!m_open || m_inTable) {
        return fail(errorMessage, QString::fromUtf8("文件状态不对，不能开始新表"));
    }
    m_table = ArchiveTableInfo();
    m_table.name = name;
    m_table.columns = columns;
    m_tableHash.reset();
    m_inTable = true;
    const QByteArray json =
        QJsonDocument(format::tableToJson(m_table, false)).toJson(QJsonDocument::Compact);
    return writeBlock(format::kBlockTable, json, errorMessage);
}

bool ArchiveWriter::writeRow(const DbRow &row, QString *errorMessage) {
    if (!m_inTable) {
        return fail(errorMessage, QString::fromUtf8("文件状态不对，不能写行"));
    }
    if (row.size() != m_table.columns.size()) {
        return fail(errorMessage,
                    QString::fromUtf8("%1 的一行有 %2 个值，应为 %3 个")
                        .arg(m_table.name)
                        .arg(row.size())
                        .arg(m_table.columns.size()));
    }
    QByteArray encoded;
    format::appendRow(&encoded, row);
    if (!m_rows.isEmpty() && m_rows.size() + encoded.size() > format::kRowsBlockBytes &&
        !flushRows(errorMessage)) {
        return false;
    }
    m_rows.append(encoded);
    ++m_table.rows;
    if (m_rows.size() >= format::kRowsBlockBytes) {
        return flushRows(errorMessage);
    }
    return true;
}

bool ArchiveWriter::endTable(QString *errorMessage) {
    if (!m_inTable || !flushRows(errorMessage)) {
        return m_inTable ? false : fail(errorMessage, QString::fromUtf8("文件状态不对，没有进行中的表"));
    }
    m_table.sha256 = QString::fromLatin1(m_tableHash.result().toHex());
    m_inTable = false;
    m_manifest.tables.append(m_table);
    QJsonObject json;
    json.insert(QStringLiteral("rows"), QString::number(m_table.rows));
    json.insert(QStringLiteral("sha256"), m_table.sha256);
    return writeBlock(format::kBlockTableEnd, QJsonDocument(json).toJson(QJsonDocument::Compact),
                      errorMessage);
}

bool ArchiveWriter::finish(QString *errorMessage) {
    if (!m_open || m_inTable) {
        return fail(errorMessage, QString::fromUtf8("文件状态不对，不能结束"));
    }
    const quint64 manifestOffset = static_cast<quint64>(m_file.pos());
    const QByteArray json =
        QJsonDocument(format::manifestToJson(m_manifest, true)).toJson(QJsonDocument::Compact);
    if (!writeBlock(format::kBlockManifest, json, errorMessage)) {
        abort();
        return false;
    }
    QByteArray trailer(format::kTrailerMagic, format::kMagicSize);
    format::appendU64(&trailer, manifestOffset);
    trailer.append(m_fileHash.result());
    if (m_file.write(trailer) != trailer.size() || !m_file.flush()) {
        abort();
        return fail(errorMessage, QString::fromUtf8("写文件失败: %1").arg(m_file.errorString()));
    }
    m_file.close();
    m_open = false;
    const QString temp = partPath(m_path);
    const QString bak = m_path + QStringLiteral(".bak");
    bool backedUp = false;
    if (QFile::exists(m_path)) {
        QFile::remove(bak);
        if (!QFile::rename(m_path, bak)) {
            QFile::remove(temp);
            return fail(errorMessage, QString::fromUtf8("无法替换已有的文件: %1").arg(m_path));
        }
        backedUp = true;
    }
    if (!QFile::rename(temp, m_path)) {
        if (backedUp) {
            QFile::rename(bak, m_path);
        }
        QFile::remove(temp);
        return fail(errorMessage, QString::fromUtf8("无法改名为目标文件: %1").arg(m_path));
    }
    if (backedUp) {
        QFile::remove(bak);
    }
    return true;
}

void ArchiveWriter::abort() {
    if (m_open) {
        m_file.close();
        QFile::remove(partPath(m_path));
    }
    m_open = false;
    m_inTable = false;
    m_rows.clear();
}

}  // namespace dbmaint
}  // namespace arp
