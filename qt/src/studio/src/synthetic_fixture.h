#ifndef ARP_STUDIO_SYNTHETIC_FIXTURE_H
#define ARP_STUDIO_SYNTHETIC_FIXTURE_H

#include "arp/studio/export.h"

#include <QString>

namespace arp {
namespace studio {

class StudioStore;

/*
 * 合成数据：没有接配置库时界面用它，自检和截图也用它。名称都带「合成」，不对应任何现场站；
 * 不写主机地址、节点 IP 和口令。接库时调用会把这些行写进库（只给自检的临时库用）。
 */
ARP_STUDIO_CORE_EXPORT bool fillSyntheticFixture(StudioStore *store, QString *error);

/* 旧版示例配置库升级：若 STDVALUNIT 为空，补写示例量纲并回填示例遥测的 SIGUNITNAMEID。 */
ARP_STUDIO_CORE_EXPORT bool ensureSyntheticUnits(StudioStore *store, QString *error);

/* 合成模板的名称（也是它的模板点表名）。 */
ARP_STUDIO_CORE_EXPORT QString syntheticModelName();

}  // namespace studio
}  // namespace arp

#endif
