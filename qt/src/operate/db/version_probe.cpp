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

extern "C" int probe_exec_params(ArpDbApi *api, ArpDbConnection *, const char *,
                                 const ArpDbParam *, int32_t) {
    remember(api);
    return ARP_DB_ERR_EXEC;
}

extern "C" int probe_query_params(ArpDbApi *api, ArpDbConnection *, const char *,
                                  const ArpDbParam *, int32_t, ArpDbTypedRowCallback, void *) {
    remember(api);
    return ARP_DB_ERR_QUERY;
}

extern "C" int probe_begin(ArpDbApi *api, ArpDbConnection *) {
    remember(api);
    return ARP_DB_ERR_TRANSACTION;
}

extern "C" int probe_commit(ArpDbApi *api, ArpDbConnection *) {
    remember(api);
    return ARP_DB_ERR_TRANSACTION;
}

extern "C" int probe_rollback(ArpDbApi *api, ArpDbConnection *) {
    remember(api);
    return ARP_DB_ERR_TRANSACTION;
}

extern "C" int probe_exec_params_affected(ArpDbApi *api, ArpDbConnection *, const char *,
                                          const ArpDbParam *, int32_t, int64_t *outAffected) {
    if (outAffected != 0) {
        *outAffected = -1;
    }
    remember(api);
    return ARP_DB_ERR_EXEC;
}

} // namespace

/* 配置检查用的探针，不是数据库驱动。mismatch 拒绝版本，incomplete 返回缺函数的表，其余返回完整接口。 */
extern "C" ARP_DB_DRIVER_EXPORT ArpDbApi *arp_db_create(int api_version) {
    if (api_version != ARP_DB_API_VERSION) {
        return 0;
    }
    const char *mode = std::getenv("ARP_DB_PROBE_MODE");
    if (mode != 0 && std::strcmp(mode, "mismatch") == 0) {
        return 0;
    }

    ProbeState *state = new ProbeState();
    std::memset(&state->api, 0, sizeof(state->api));
    state->api.destroy = probe_destroy;
    state->api.open = probe_open;
    state->api.close = probe_close;
    state->api.exec = probe_exec;
    state->api.query = probe_query;
    state->api.exec_params = probe_exec_params;
    state->api.query_params = probe_query_params;
    state->api.begin = probe_begin;
    state->api.commit = probe_commit;
    state->api.rollback = probe_rollback;
    state->api.exec_params_affected = probe_exec_params_affected;
    state->api.last_error = probe_last_error;
    state->api.impl = state;
    if (mode != 0 && std::strcmp(mode, "incomplete") == 0) {
        state->api.commit = 0;
    }
    return &state->api;
}
