#include "arp/proto_debug/schema_columns.h"

#include <cstring>

namespace arp {
namespace proto_debug {
namespace {

template <typename T, int N>
int countOf(const T (&)[N]) {
    return N;
}

// CFGCOMMPORT：端口编号、所在节点、规约号和板内序号。
const char* const kCfgCommPortColumns[] = {
    "PORTID",
    "PORTLOGICID",
    "NODEALIAID",
    "PORTINSECTID",
    "SLAVEPORTINSECTID",
    "PORTPROTOCOLID",
    "PORTTYPE",
    "SECTID",
    "BOUNDNET",
    "IFOPENED",
    "MAINSLAVE"
};

// PORTMODEL：端口模板编号，用来对照板内端口，不另建端口类。
const char* const kPortModelColumns[] = {
    "ID",
    "SECTTYPE",
    "PORTINSECTID",
    "PORTTYPE",
    "PORTPROTOCOLID"
};

// PROTOCOLS / STDPROTOCOL：只取已有规约编号和名称，不按名称派生规约类。
const char* const kProtocolsColumns[] = {
    "ID",
    "PROTOCOLID",
    "PROTOCOLNAME",
    "REALPROTOCOLID"
};

const char* const kStdProtocolColumns[] = {
    "PROTOCOLID",
    "PROTOCOLNAME",
    "TAGINFO"
};

// RTNODEINFO：节点编号，以及 A/B 双网通道状态。不另造监视表。
const char* const kRtNodeInfoColumns[] = {
    "NODEID",
    "NODEALIAID",
    "SECTID",
    "ABFLAG",
    "BDOUBLENET",
    "CARD1STATUS",
    "CARD2STATUS",
    "PROTOCOLTYPE"
};

// CFGSECTION：间隔/板卡编号，不取名称。
const char* const kCfgSectionColumns[] = {
    "SECTID",
    "SECTALIAID",
    "NODEALIAID",
    "SEQINNODE",
    "SECTTYPE"
};

struct ColumnList {
    const char* table;
    const char* const* columns;
    int count;
};

const ColumnList kLists[] = {
    {"CFGCOMMPORT", kCfgCommPortColumns, countOf(kCfgCommPortColumns)},
    {"PORTMODEL", kPortModelColumns, countOf(kPortModelColumns)},
    {"PROTOCOLS", kProtocolsColumns, countOf(kProtocolsColumns)},
    {"STDPROTOCOL", kStdProtocolColumns, countOf(kStdProtocolColumns)},
    {"RTNODEINFO", kRtNodeInfoColumns, countOf(kRtNodeInfoColumns)},
    {"CFGSECTION", kCfgSectionColumns, countOf(kCfgSectionColumns)}
};

bool validTable(int index) {
    return index >= 0 && index < kSchemaTableCount;
}

}  // namespace

const char* schemaTableName(SchemaTable table) {
    const int index = static_cast<int>(table);
    if (!validTable(index)) {
        return "";
    }
    return kLists[index].table;
}

int schemaColumnCount(SchemaTable table) {
    const int index = static_cast<int>(table);
    if (!validTable(index)) {
        return 0;
    }
    return kLists[index].count;
}

const char* schemaColumnName(SchemaTable table, int columnIndex) {
    const int index = static_cast<int>(table);
    if (!validTable(index)) {
        return "";
    }
    if (columnIndex < 0 || columnIndex >= kLists[index].count) {
        return "";
    }
    return kLists[index].columns[columnIndex];
}

bool isMonitorColumn(const char* table, const char* column) {
    if (table == 0 || column == 0 || table[0] == '\0' || column[0] == '\0') {
        return false;
    }
    for (int i = 0; i < kSchemaTableCount; ++i) {
        if (std::strcmp(kLists[i].table, table) != 0) {
            continue;
        }
        for (int c = 0; c < kLists[i].count; ++c) {
            if (std::strcmp(kLists[i].columns[c], column) == 0) {
                return true;
            }
        }
        return false;
    }
    return false;
}

}  // namespace proto_debug
}  // namespace arp
