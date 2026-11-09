#ifndef ARP_DB_API_H
#define ARP_DB_API_H

/*
 * 驱动与主程序之间的 C ABI，版本号固定为 1。
 * 不要把 C++ 对象、QString 或 std::string 穿过这个边界。
 * 主程序只通过 QLibrary 解析 ARP_DB_CREATE_SYMBOL，不要直接链接驱动。
 * 自然对齐；调用方不要重排字段。
 * query 的文本是 UTF-8。values[i] 为 NULL 表示 SQL NULL，空串表示空字符串。
 * 二进制列目前按文本传出，遇到 0 字节会截断；带长度的接口以后再加。
 */

#if defined(_WIN32)
#  if defined(ARP_DB_DRIVER_BUILD)
#    define ARP_DB_DRIVER_EXPORT __declspec(dllexport)
#  else
#    define ARP_DB_DRIVER_EXPORT
#  endif
#else
#  if defined(ARP_DB_DRIVER_BUILD)
#    define ARP_DB_DRIVER_EXPORT __attribute__((visibility("default")))
#  else
#    define ARP_DB_DRIVER_EXPORT
#  endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define ARP_DB_API_VERSION 1
#define ARP_DB_CREATE_SYMBOL "arp_db_create"

#define ARP_DB_OK 0
#define ARP_DB_ERR_ARGUMENT 1
#define ARP_DB_ERR_OPEN 2
#define ARP_DB_ERR_EXEC 3
#define ARP_DB_ERR_QUERY 4
#define ARP_DB_ERR_CLOSED 5

typedef struct ArpDbConnection ArpDbConnection;

typedef struct ArpDbOpenParams {
    const char *host;
    int port;
    const char *database;
    const char *user;
    const char *password;
} ArpDbOpenParams;

/*
 * 返回 0 继续下一行，返回非 0 提前结束。
 * column_names 与 values 只在回调期间有效。
 * column_count 为 0 时，两个数组指针可以为 NULL。
 */
typedef int (*ArpDbRowCallback)(
    void *user_data,
    int column_count,
    const char *const *column_names,
    const char *const *values);

typedef struct ArpDbApi {
    void (*destroy)(struct ArpDbApi *api);
    int (*open)(struct ArpDbApi *api,
                const ArpDbOpenParams *params,
                ArpDbConnection **out_connection);
    void (*close)(struct ArpDbApi *api, ArpDbConnection *connection);
    int (*exec)(struct ArpDbApi *api, ArpDbConnection *connection, const char *sql);
    int (*query)(struct ArpDbApi *api,
                 ArpDbConnection *connection,
                 const char *sql,
                 ArpDbRowCallback callback,
                 void *user_data);
    const char *(*last_error)(struct ArpDbApi *api);
    void *impl;
} ArpDbApi;

typedef ArpDbApi *(*ArpDbCreateFn)(int api_version);

#if defined(ARP_DB_DRIVER_BUILD)
ARP_DB_DRIVER_EXPORT ArpDbApi *arp_db_create(int api_version);
#endif

#ifdef __cplusplus
}
#endif

#endif
