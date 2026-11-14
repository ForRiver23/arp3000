#ifndef ARP_DB_API_H
#define ARP_DB_API_H

/*
 * 驱动与主程序之间的 C ABI。
 *
 * 版本 1：文本接口。查询结果的值是 0 结尾的文本指针，NULL 用空指针表示。
 *         二进制列按文本传出，遇到 0 字节会截断，所以不能用于二进制数据。
 * 版本 2：在版本 1 的基础上增加参数化执行和带类型、带长度的结果。
 *         二进制列按原始字节传出，0 字节不截断。参数用占位符 ? 和绑定值。
 * 版本 3：在版本 2 的基础上增加事务（开始、提交、回滚）和带受影响行数的参数化执行。
 *
 * ABI 规则：
 *   1. 主程序依次调用 arp_db_create(3)、arp_db_create(2)、arp_db_create(1)，取驱动支持的
 *      最高版本；驱动不支持某个版本时返回空指针。高版本的表以低版本的表开头，
 *      所以同一块内存可以当低版本的表使用，各版本的函数指针在同一个结构里。
 *      旧驱动对 arp_db_create(3) 返回空指针，主程序据此知道没有事务接口。
 *   2. 结构体按自然对齐布局，字段顺序不能改。新增字段只能加在末尾，并增加版本号。
 *   3. 固定宽度类型：整数用 int32_t、int64_t，长度用 size_t，指针大小按平台。
 *   4. 文本一律 UTF-8。版本 2 的文本长度以字节计，不含结尾的 0。
 *   5. 版本 2 的结果值：type 为 ARP_DB_VALUE_NULL 时 data 为空，length 为 0；
 *      ARP_DB_VALUE_TEXT 与 ARP_DB_VALUE_BYTES 的 data 指向 length 个字节，length 为 0 时
 *      data 仍非空，以区分空串、空二进制和 NULL。
 *   6. 版本 2 的回调数组和值只在回调期间有效。
 *   7. 不要把 C++ 对象、QString 或 std::string 穿过这个边界。
 *   8. 主程序只通过 QLibrary 解析 ARP_DB_CREATE_SYMBOL，不直接链接驱动。
 *   9. 口令不经过这个边界之外的任何地方：open 的参数里有口令，驱动不记录它。
 */

#include <stddef.h>
#include <stdint.h>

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
#define ARP_DB_API_VERSION_2 2
#define ARP_DB_API_VERSION_3 3
#define ARP_DB_CREATE_SYMBOL "arp_db_create"

#define ARP_DB_OK 0
#define ARP_DB_ERR_ARGUMENT 1
#define ARP_DB_ERR_OPEN 2
#define ARP_DB_ERR_EXEC 3
#define ARP_DB_ERR_QUERY 4
#define ARP_DB_ERR_CLOSED 5
#define ARP_DB_ERR_TRANSACTION 6  /* 版本 3：事务开始、提交、回滚失败，或嵌套开始、没有事务时提交 */
#define ARP_DB_ERR_UNSUPPORTED 7  /* 版本 3：连接的数据库不支持事务 */

/* 版本 2 的参数类型。 */
#define ARP_DB_PARAM_NULL 0
#define ARP_DB_PARAM_TEXT 1     /* data 指向 UTF-8 字节，length 为字节数 */
#define ARP_DB_PARAM_BYTES 2    /* data 指向原始字节，length 为字节数 */
#define ARP_DB_PARAM_INTEGER 3  /* integer 有效 */
#define ARP_DB_PARAM_REAL 4     /* real 有效 */

/* 版本 2 的结果值类型。 */
#define ARP_DB_VALUE_NULL 0
#define ARP_DB_VALUE_TEXT 1
#define ARP_DB_VALUE_BYTES 2

typedef struct ArpDbConnection ArpDbConnection;

typedef struct ArpDbOpenParams {
    const char *host;
    int port;
    const char *database;
    const char *user;
    const char *password;
} ArpDbOpenParams;

/*
 * 版本 1 的回调。返回 0 继续下一行，返回非 0 提前结束。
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

/* 版本 2 的参数。 */
typedef struct ArpDbParam {
    int32_t type;
    int32_t reserved;     /* 对齐用，填 0 */
    size_t length;
    const void *data;
    int64_t integer;
    double real;
} ArpDbParam;

/* 版本 2 的结果值。 */
typedef struct ArpDbValue {
    int32_t type;
    int32_t reserved;     /* 对齐用 */
    size_t length;
    const void *data;
} ArpDbValue;

/* 版本 2 的回调。返回 0 继续，非 0 提前结束。 */
typedef int (*ArpDbRowCallbackV2)(
    void *user_data,
    int32_t column_count,
    const char *const *column_names,
    const ArpDbValue *values);

typedef struct ArpDbApiV2 {
    ArpDbApi base;  /* 必须是第一个成员：版本 1 的全部函数 */
    int (*exec_params)(struct ArpDbApiV2 *api,
                       ArpDbConnection *connection,
                       const char *sql,
                       const ArpDbParam *params,
                       int32_t param_count);
    int (*query_params)(struct ArpDbApiV2 *api,
                        ArpDbConnection *connection,
                        const char *sql,
                        const ArpDbParam *params,
                        int32_t param_count,
                        ArpDbRowCallbackV2 callback,
                        void *user_data);
} ArpDbApiV2;

/*
 * 版本 3 的事务与受影响行数。
 *
 * 事务按连接：begin 之后同一连接上的 exec、exec_params、exec_params_affected 都在事务里，
 * 直到 commit 或 rollback。不支持嵌套：事务进行中再 begin 返回 ARP_DB_ERR_TRANSACTION。
 * 没有进行中的事务时 commit、rollback 返回 ARP_DB_ERR_TRANSACTION。
 * commit 失败时驱动回滚这次事务，返回后连接不在事务里。
 * close 时还有进行中的事务，驱动先回滚再关闭。
 * 数据库本身不支持事务时 begin 返回 ARP_DB_ERR_UNSUPPORTED。
 * Oracle、达梦、MySQL 的 DDL（CREATE、ALTER、DROP、TRUNCATE）会隐式提交，事务里只放 DML。
 *
 * exec_params_affected 与 exec_params 相同，另把受影响行数写到 out_affected（可为空）。
 * 只对 INSERT、UPDATE、DELETE 有意义；数据库给不出时写 -1。
 * UPDATE 的行数是匹配条件的行数（MySQL 驱动连接时打开 CLIENT_FOUND_ROWS），
 * 新值与旧值相同的行也计入，各库一致。
 */
typedef struct ArpDbApiV3 {
    ArpDbApiV2 base;  /* 必须是第一个成员：版本 2 的全部函数 */
    int (*begin)(struct ArpDbApiV3 *api, ArpDbConnection *connection);
    int (*commit)(struct ArpDbApiV3 *api, ArpDbConnection *connection);
    int (*rollback)(struct ArpDbApiV3 *api, ArpDbConnection *connection);
    int (*exec_params_affected)(struct ArpDbApiV3 *api,
                                ArpDbConnection *connection,
                                const char *sql,
                                const ArpDbParam *params,
                                int32_t param_count,
                                int64_t *out_affected);
} ArpDbApiV3;

typedef ArpDbApi *(*ArpDbCreateFn)(int api_version);

#if defined(ARP_DB_DRIVER_BUILD)
ARP_DB_DRIVER_EXPORT ArpDbApi *arp_db_create(int api_version);
#endif

#ifdef __cplusplus
}
#endif

#endif
