// 按大小轮换的追加写文件。运行日志、arp_launcher 记录的子进程输出都用它，免得日志把盘写满。
//
// 写之前发现超过上限就轮换：<文件> → <文件>.1 → … → <文件>.<份数-1>，
// 最老的一份删掉，再新开 <文件>。份数包括正在写的这一份。
// 不是线程安全的，多线程写时调用方加锁。

#ifndef ARP_CORE_ROTATING_FILE_H
#define ARP_CORE_ROTATING_FILE_H

#include "arp/core/export.h"

#include <QString>
#include <QtGlobal>

#include <memory>

class QByteArray;
class QFile;

namespace arp {
namespace core {

class ARP_CORE_RUNTIME_EXPORT RotatingFile {
public:
    RotatingFile();
    ~RotatingFile();

    // 追加方式打开 path（目录必须已存在）。maxBytes 是单份上限，files 是连当前一份在内的份数，
    // 至少 1（为 1 时超限就清空重写）。失败时写 error 并返回 false。
    bool open(const QString &path, qint64 maxBytes, int files, QString *error);
    void close();
    bool isOpen() const;
    QString fileName() const;

    // 写一段（通常是一整行），写完立即 flush。当前一份非空且写入后会超过上限时先轮换。
    bool write(const QByteArray &data);

private:
    void rotate();
    QString backupName(int index) const;

    std::unique_ptr<QFile> m_file;
    QString m_path;
    qint64 m_maxBytes;
    int m_files;
    qint64 m_size;

    RotatingFile(const RotatingFile &) = delete;
    RotatingFile &operator=(const RotatingFile &) = delete;
};

}  // namespace core
}  // namespace arp

#endif  // ARP_CORE_ROTATING_FILE_H
