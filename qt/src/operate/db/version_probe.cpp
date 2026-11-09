#include "arp_db_api.h"

#include <QtGlobal>

#include <cstring>
#include <cstdlib>

namespace {

void writeError(char *error, int errorSize, const char *message) {
    if (error == 0 || errorSize <= 0) {
        return;
    }
    if (message == 0) {
        message = "";
    }
    int count = static_cast<int>(std::strlen(message));
    if (count >= errorSize) {
        count = errorSize - 1;
    }
    if (count > 0) {
        std::memcpy(error, message, static_cast<size_t>(count));
    }
    error[count] = '\0';
}

struct ProbeState {
    ArpDbApi api;
};

extern "C" void probe_destroy(ArpDbApi *api) {
    delete reinterpret_cast<ProbeState *>(api);
}

extern "C" int probe_open(ArpDbApi *, const ArpDbConnParams *, char *error, int errorSize) {
    writeError(error, errorSize, "不应被调用");
    return ARP_DB_ERR;
}

extern "C" void probe_close(ArpDbApi *) {}

extern "C" int probe_exec(ArpDbApi *, const char *, char *error, int errorSize) {
    writeError(error, errorSize, "不应被调用");
    return ARP_DB_ERR;
}

extern "C" int probe_query(ArpDbApi *, const char *, ArpDbRowCallback, void *, char *error, int errorSize) {
    writeError(error, errorSize, "不应被调用");
    return ARP_DB_ERR;
}

} // namespace

/* 配置检查用的探针，不是数据库驱动。mismatch 返回错误版本，其余情况返回版本 1 但不连接数据库。 */
extern "C" Q_DECL_EXPORT ArpDbApi *arp_db_create(int requested_version) {
    if (requested_version != ARP_DB_API_VERSION) {
        return 0;
    }
    const char *mode = std::getenv("ARP_DB_PROBE_MODE");
    if (mode != 0 && std::strcmp(mode, "mismatch") == 0) {
        ArpDbApi *api = new ArpDbApi();
        api->version = 99;
        api->destroy = 0;
        api->open = 0;
        api->close = 0;
        api->exec = 0;
        api->query = 0;
        return api;
    }

    ProbeState *state = new ProbeState();
    state->api.version = ARP_DB_API_VERSION;
    state->api.destroy = probe_destroy;
    state->api.open = probe_open;
    state->api.close = probe_close;
    state->api.exec = probe_exec;
    state->api.query = probe_query;
    return &state->api;
}
