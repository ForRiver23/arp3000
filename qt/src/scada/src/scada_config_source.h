#ifndef ARP_SCADA_SCADA_CONFIG_SOURCE_H
#define ARP_SCADA_SCADA_CONFIG_SOURCE_H

#include <QString>

namespace arp {
namespace db { class Database; }

namespace scada {

class ScadaRuntime;

// 点表与限值的装载源：经 arp_config 从数据库读出，灌入 ScadaRuntime。
// 装载失败时运行库不做任何改动，错误说明放在 error 里。
class ScadaConfigSource {
public:
    static bool load(arp::db::Database *db, ScadaRuntime *runtime, QString *error);
};

} // namespace scada
} // namespace arp

#endif
