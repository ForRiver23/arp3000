#ifndef ARP_STUDIO_LINK_API_H
#define ARP_STUDIO_LINK_API_H

/* 其他模块可选实现的 C 接口。没有这些符号时，studio 使用内存示例。
 * 不传递口令。节点地址由 studio 丢弃，不从这里写入。
 */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ArpStudioSink {
    void* ctx;
    int (*add_row)(void* ctx, const char* table_name);
    int (*set_cell)(void* ctx, const char* table_name, int row,
                    const char* column_name, const char* value);
    int (*add_message)(void* ctx, const char* time_text, const char* direction,
                       const char* module_name, const char* net_name,
                       const char* category, const char* hex_text);
    int (*set_db)(void* ctx, const char* driver, const char* library_name,
                  const char* host, const char* port, const char* database_name,
                  const char* user_name);
} ArpStudioSink;

#ifdef __cplusplus
}
#endif

#endif
