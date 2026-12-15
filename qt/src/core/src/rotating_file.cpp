#include "arp/core/rotating_file.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>

namespace arp {
namespace core {

namespace {

qint64 currentDiskSize(const QString &path) {
    QFileInfo info(path);
    info.setCaching(false);
    return info.exists() ? info.size() : 0;
}

QString makeBackupName(const QString &path, int index) {
    return path + QLatin1Char('.') + QString::number(index);
}

void rotateFile(std::unique_ptr<QFile> *fileSlot, const QString &path, qint64 maxBytes, int files,
                qint64 incomingBytes, qint64 *sizeOut) {
    if (*fileSlot) {
        (*fileSlot)->close();
        fileSlot->reset();
    }
    // 同一个文件可能还有别的进程在写（同一程序开了两份），或打开已有大文件后已被别的进程轮换过：
    // 统一按关闭句柄后的无缓存真实磁盘尺寸复核，阈值与 write 触发条件对齐，不凭可能陈旧的 m_size 二次轮换。
    const qint64 diskSize = currentDiskSize(path);
    const bool shouldRotate =
        incomingBytes > 0 ? (diskSize > 0 && diskSize + incomingBytes > maxBytes)
                          : (diskSize >= maxBytes);
    if (shouldRotate) {
        if (files <= 1) {
            QFile::remove(path);
        } else {
            for (int i = files - 2; i >= 1; --i) {
                const QString src = makeBackupName(path, i);
                const QString dst = makeBackupName(path, i + 1);
                if (!QFile::exists(src)) {
                    continue;
                }
                if (QFile::exists(dst) && !QFile::remove(dst)) {
                    continue;
                }
                QFile::rename(src, dst);
            }
            const QString firstBackup = makeBackupName(path, 1);
            if (!QFile::exists(firstBackup) || QFile::remove(firstBackup)) {
                QFile::rename(path, firstBackup);
            }
        }
    }
    // Windows 上旧备份或原文件被别的进程临时占用时 remove/rename 可能失败：
    // 以全新 QFile 实例重新打开原路径追加续写，并刷新无缓存真实尺寸，确保后续日志不丢失。
    fileSlot->reset(new QFile(path));
    if (!(*fileSlot)->open(QIODevice::WriteOnly | QIODevice::Append)) {
        fileSlot->reset();
        *sizeOut = 0;
        return;
    }
    *sizeOut = currentDiskSize(path);
}

}  // namespace

RotatingFile::RotatingFile() : m_maxBytes(0), m_files(1), m_size(0) {}

RotatingFile::~RotatingFile() { close(); }

bool RotatingFile::open(const QString &path, qint64 maxBytes, int files, QString *error) {
    close();
    m_path = path;
    m_maxBytes = maxBytes > 0 ? maxBytes : 1;
    m_files = files > 0 ? files : 1;
    m_file.reset(new QFile(path));
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::Append)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法打开 %1：%2").arg(path, m_file->errorString());
        }
        m_file.reset();
        return false;
    }
    m_size = currentDiskSize(path);
    return true;
}

void RotatingFile::close() {
    if (m_file) {
        m_file->close();
        m_file.reset();
    }
    m_size = 0;
}

bool RotatingFile::isOpen() const { return m_file && m_file->isOpen(); }

QString RotatingFile::fileName() const { return m_path; }

bool RotatingFile::write(const QByteArray &data) {
    if (!isOpen()) {
        return false;
    }
    if (data.isEmpty()) {
        return true;
    }
    if (m_size > 0 && m_size + data.size() > m_maxBytes) {
        rotateFile(&m_file, m_path, m_maxBytes, m_files, data.size(), &m_size);
        if (!isOpen()) {
            return false;
        }
    }
    const qint64 written = m_file->write(data);
    m_file->flush();
    if (written > 0) {
        m_size += written;
    }
    return written == data.size();
}

QString RotatingFile::backupName(int index) const {
    return makeBackupName(m_path, index);
}

void RotatingFile::rotate() {
    rotateFile(&m_file, m_path, m_maxBytes, m_files, 0, &m_size);
}

}  // namespace core
}  // namespace arp
