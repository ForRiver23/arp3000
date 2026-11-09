#ifndef ARP_DB_API_H
#define ARP_DB_API_H

/* 驱动动态库的 C 接口，版本 1。主库通过 QLibrary 加载，不把 C++ 对象传过动态库边界。 */

#ifdef __cplusplus
extern "C" {
#endif

#define ARP_DB_API_VERSION 1
#define ARP_DB_OK 0
#define ARP_DB_ERR 1
#define ARP_DB_ERROR_SIZE 1024

typedef struct ArpDbConnParams {
    const char *driver;
    const char *host;
    int port;
    const char *database;
    const char *user;
    const char *password;
} ArpDbConnParams;

/* values 中的空指针表示该列为空。回调返回前指针保持有效。 */
typedef void (*ArpDbRowCallback)(
    void *user_data,
    int column_count,
    const char *const *column_names,
    const char *const *values);

typedef struct ArpDbApi ArpDbApi;

struct ArpDbApi {
    int version;
    void (*destroy)(ArpDbApi *api);
    int (*open)(ArpDbApi *api, const ArpDbConnParams *params, char *error, int error_size);
    void (*close)(ArpDbApi *api);
    int (*exec)(ArpDbApi *api, const char *sql, char *error, int error_size);
    int (*query)(ArpDbApi *api,
                 const char *sql,
                 ArpDbRowCallback callback,
                 void *user_data,
                 char *error,
                 int error_size);
};

typedef ArpDbApi *(*ArpDbCreateFn)(int requested_version);

/* 驱动库导出的唯一创建函数。请求的版本不是 1 时返回空指针。 */
ArpDbApi *arp_db_create(int requested_version);

#ifdef __cplusplus
}
#endif

#endif
