#ifndef ARP_HISSTORE_CLICKHOUSE_HTTP_H
#define ARP_HISSTORE_CLICKHOUSE_HTTP_H

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace hisstore {

/* ClickHouse HTTP 接口的地址与身份。口令已从环境变量取出，只在内存里。 */
struct ClickHouseEndpoint {
    QString host;
    quint16 port;
    QString database;
    QString user;
    QString password;
    int timeoutMs;

    ClickHouseEndpoint();
};

/* 响应体的接收方：数据边收边交（已去掉分块编码）。onData 返回假时提前结束，post 仍按成功返回。 */
class ClickHouseBodySink {
public:
    virtual ~ClickHouseBodySink();
    virtual bool onData(const char *data, int size) = 0;
};

/*
 * ClickHouse HTTP 接口的最小客户端（模块内部用）。阻塞式：一次请求一条连接（Connection: close），
 * 不需要事件循环，任何线程都能用（历史存储进程、历史查询的工作线程、报表所在的界面线程）。
 * SQL 放在 URL 的 query 参数里，body 是随请求发的数据（INSERT 的行，可空）；settings 是附加的
 * ClickHouse 设置（URL 参数，如 mutations_sync=1）。身份用 X-ClickHouse-User、X-ClickHouse-Key 头。
 * 只支持 http。成功指 HTTP 200；其他状态把 ClickHouse 返回的错误文字放进 error。
 */
bool clickHousePost(const ClickHouseEndpoint &endpoint, const QString &query,
                    const QByteArray &body, const QList<QPair<QString, QString> > &settings,
                    ClickHouseBodySink *sink, QString *error);

/* 同上，响应体整个收下（DDL、计数这类短结果用）。 */
bool clickHousePost(const ClickHouseEndpoint &endpoint, const QString &query,
                    const QByteArray &body, QByteArray *response, QString *error);

} // namespace hisstore
} // namespace arp

#endif
