#ifndef ARP_WF_CHECK_SUPPORT_H
#define ARP_WF_CHECK_SUPPORT_H

#include "arp/wf/wf_config.h"

#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <functional>

namespace arp {
namespace db {
class Database;
}

namespace wf {
namespace test {

// 三个五防自检共用：命令行、核对计数、临时 SQLite 库、等事件循环。

// 把 Windows 控制台设成 UTF-8，再处理 --help、--version。返回 -1 表示接着跑；否则是程序该返回的值。
// 参数个数不对时打用法到 stderr，返回 2。
int standardOptions(const QStringList &args, const char *program, const char *summary);

// 逐项核对，失败的项写到 stderr（程序名: 失败：说明），最后打印通过数与总数。
class Checks {
public:
    explicit Checks(const char *program);

    bool expect(bool condition, const QString &what);
    bool expectText(const QString &got, const QString &want, const QString &what);
    bool expectInt(qint64 got, qint64 want, const QString &what);
    void section(const QString &title);
    void fail(const QString &message);
    // 打印汇总，全部通过返回 0，否则 1。
    int finish() const;

private:
    const char *m_program;
    int m_total;
    int m_failed;
};

// 在临时目录（每次运行唯一，结束时删除）建 SQLite 库，执行建库脚本和五防合成夹具。
// args 是 程序名 驱动 建库脚本 夹具。
bool openFixture(const QStringList &args, const QTemporaryDir &dir, db::Database *db,
                 QString *error);
// 从库里装五防配置。
bool loadTables(db::Database *db, WfTables *out, QString *error);

// 跑事件循环直到 condition 为真或超时；返回 condition 最后的值。
bool waitUntil(const std::function<bool()> &condition, int timeoutMs);

}  // namespace test
}  // namespace wf
}  // namespace arp

#endif
