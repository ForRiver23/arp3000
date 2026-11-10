#include "arp/db/arp_db_api.h"

#include <QByteArray>

#include <cstdlib>
#include <cstring>

namespace {

struct ProbeState {
    ArpDbApi api;
    QByteArray lastError;
};

extern "C" const char *probe_last_error(ArpDbApi *api) {
    if (api == 0 || api->impl == 0) {
        return "";
    }
    return static_cast<ProbeState *>(api->impl)->lastError.constData();
}

void remember(ArpDbApi *api) {
    if (api == 0 || api->impl == 0) {
        return;
    }
    static_cast<ProbeState *>(api->impl)->lastError = QByteArray("不应被调用");
}

extern "C" void probe_destroy(ArpDbApi *api) {
    if (api == 0 || api->impl == 0) {
        return;
    }
    delete static_cast<ProbeState *>(api->impl);
}

extern "C" int probe_open(ArpDbApi *api, const ArpDbOpenParams *, ArpDbConnection **outConnection) {
    if (outConnection != 0) {
        *outConnection = 0;
    }
    remember(api);
    return ARP_DB_ERR_OPEN;
}

extern "C" void probe_close(ArpDbApi *, ArpDbConnection *) {}

extern "C" int probe_exec(ArpDbApi *api, ArpDbConnection *, const char *) {
    remember(api);
    return ARP_DB_ERR_EXEC;
}

extern "C" int probe_query(ArpDbApi *api, ArpDbConnection *, const char *, ArpDbRowCallback, void *) {
    remember(api);
    return ARP_DB_ERR_QUERY;
}

} // namespace

/* 配置检查用的探针，不是数据库驱动。mismatch 拒绝版本 1，其余情况返回完整接口但不连接数据库。 */
extern "C" ARP_DB_DRIVER_EXPORT ArpDbApi *arp_db_create(int api_version) {
    if (api_version != ARP_DB_API_VERSION) {
        return 0;
    }
    const char *mode = std::getenv("ARP_DB_PROBE_MODE");
    if (mode != 0 && std::strcmp(mode, "mismatch") == 0) {
        return 0;
    }

    ProbeState *state = new ProbeState();
    state->api.destroy = probe_destroy;
    state->api.open = probe_open;
    state->api.close = probe_close;
    state->api.exec = probe_exec;
    state->api.query = probe_query;
    state->api.last_error = probe_last_error;
    state->api.impl = state;
    return &state->api;
}
