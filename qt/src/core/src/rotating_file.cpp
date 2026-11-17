#include "arp/core/rotating_file.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>

namespace arp {
namespace core {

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
    m_size = m_file->size();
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
    if (m_size > 0 && m_size + data.size() > m_maxBytes) {
        rotate();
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
    return m_path + QLatin1Char('.') + QString::number(index);
}

void RotatingFile::rotate() {
    m_file->close();
    // 同一个文件可能还有别的进程在写（同一程序开了两份）。它刚轮换过时文件已经变小，这里只重新打开。
    // Windows 上别的进程开着文件时改名会失败，这时继续往原文件追加，不丢内容。
    if (QFileInfo(m_path).size() >= m_maxBytes || m_size >= m_maxBytes) {
        if (m_files <= 1) {
            QFile::remove(m_path);
        } else {
            QFile::remove(backupName(m_files - 1));
            for (int i = m_files - 2; i >= 1; --i) {
                QFile::rename(backupName(i), backupName(i + 1));
            }
            QFile::rename(m_path, backupName(1));
        }
    }
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::Append)) {
        m_file.reset();
        m_size = 0;
        return;
    }
    m_size = m_file->size();
}

}  // namespace core
}  // namespace arp
