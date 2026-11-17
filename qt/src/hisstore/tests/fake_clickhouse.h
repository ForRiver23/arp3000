#ifndef ARP_HISSTORE_TESTS_FAKE_CLICKHOUSE_H
#define ARP_HISSTORE_TESTS_FAKE_CLICKHOUSE_H

#include <QByteArray>
#include <QMap>
#include <QMutex>
#include <QPair>
#include <QString>
#include <QThread>
#include <QtGlobal>

#include <atomic>

namespace arp {
namespace hisstore {

/*
 * 自检用的 ClickHouse HTTP 接口替身（只在自检里用，不进产品）。本机和 CI 的 Windows 作业没有 ClickHouse，
 * 用它在本机核对 ClickHouseBackend 的 HTTP 收发、RowBinary 编解码和分块读取；真实的 SQL 语义
 * （FINAL 去重、ALTER DELETE）由 CI 的 Linux 作业连真的 ClickHouse 核对（ARP_CLICKHOUSE_URL）。
 *
 * 只认 ClickHouseBackend 发的几种语句：INSERT ... FORMAT RowBinary（按排序键 LINKID、YMD 覆盖）、
 * SELECT 段（LINKID IN、YMD 上下界，按 LINKID、YMD 排序，FORMAT RowBinary）、SELECT count()、
 * ALTER TABLE ... DELETE（要带 mutations_sync）、SELECT 1；CREATE、DROP 直接回成功；其余回 HTTP 400。
 * 行的解析按 RowBinary 规范另写一份，不用后端的编解码。响应用很小的分块发，核对边收边解。
 * 监听 127.0.0.1 上系统分配的端口，每次运行不同（CLAUDE.md「自检隔离」）。
 */
class FakeClickHouse : public QThread {
public:
    FakeClickHouse();
    ~FakeClickHouse() override;

    /* 开始监听，返回端口；失败返回 0。 */
    quint16 begin();
    void end();

    /* 收到的请求数、INSERT 数、带了身份头的请求数（核对后端发了 X-ClickHouse-User）。 */
    int requests() const { return m_requests.load(); }
    int inserts() const { return m_inserts.load(); }
    int withUser() const { return m_withUser.load(); }
    /* 表里现有的行数。 */
    int rowCount();

protected:
    void run() override;

private:
    struct Row {
        qint64 LINKID;
        quint32 YMD;
        // 读时要的列（MAXVALUE 到 SUMVALUE、CURVEVALUE），插入时按 RowBinary 原样留下。
        QByteArray readColumns;
    };

    QByteArray handle(const QByteArray &target, const QByteArray &headers, const QByteArray &body);

    QMutex m_mutex;
    QMap<QPair<qint64, quint32>, Row> m_rows;
    std::atomic<bool> m_stop;
    std::atomic<int> m_port;
    std::atomic<int> m_requests;
    std::atomic<int> m_inserts;
    std::atomic<int> m_withUser;
};

} // namespace hisstore
} // namespace arp

#endif
