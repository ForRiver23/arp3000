#ifndef ARP_AGVC_REGISTER_STUDIO_H
#define ARP_AGVC_REGISTER_STUDIO_H

#include "arp/agvc/studio_export.h"

#include "arp/agvc/types.h"
#include "arp/studio/studio_validator.h"

#include <QString>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace studio {
class StudioRegistry;
class StudioStore;
}  // namespace studio

namespace agvc {

/*
 * 组态工具的「AGVC 控制组态」分区（库 arp_agvc_studio）。
 * 树：调节对象（AGVCADJUSTOBJ）→ 各调节对象页（对象信息 AGVCADJUSTOBJ、控制参数 CFGAGVCPARAM、
 * 虚装置映射 CFGAGVCVIRTUAL、可控机组 CFGAGVCUNIT）；支持右键增删调节对象、表单与表格编辑、
 * 静态校验（复用 PackageValidator）、导入导出加密 .arpctl 策略包。
 * 保存走 StudioStore 统一事务与 OnlineModifyLog，驱动运行中的 arp_mod_agvc 无重启无扰热重载。
 * 页面键：agvc.objects、agvc.object:<AGVCADJUSTOBJID>。
 */
ARP_AGVC_STUDIO_EXPORT void registerStudio(arp::studio::StudioRegistry *registry);

/* 校验 StudioStore 中的全部 AGVC 调节对象（复用 PackageValidator），返回定位到页与列的校验问题。 */
ARP_AGVC_STUDIO_EXPORT QVector<arp::studio::ValidationIssue> validateAgvcConfig(
    const arp::studio::StudioStore *store);

/* 从 StudioStore 内存缓存拼装单个调节对象的 ObjectPackage（供校验与导出 .arpctl 共用）。 */
ARP_AGVC_STUDIO_EXPORT bool buildObjectPackageFromStore(const arp::studio::StudioStore *store,
                                                        qint64 objectId, ObjectPackage *out,
                                                        QString *error);

/* 校验通过后从 StudioStore 导出单个调节对象的加密 .arpctl 策略包（校验失败严禁导出）。 */
ARP_AGVC_STUDIO_EXPORT bool exportObjectPackageFromStore(const arp::studio::StudioStore *store,
                                                         qint64 objectId, const QString &path,
                                                         QString *error);

/* 将 ObjectPackage 原子写入 StudioStore 的 4 张 AGVC 关系表（同事务记 OnlineModifyLog）。 */
ARP_AGVC_STUDIO_EXPORT bool applyObjectPackageToStore(arp::studio::StudioStore *store,
                                                      const ObjectPackage &pkg, QString *error);

/* 在 StudioStore 中新建一个带缺省参数的 AGVC 调节对象（同时建 AGVCADJUSTOBJ / CFGAGVCPARAM /
 * CFGAGVCVIRTUAL），同事务提交。 */
ARP_AGVC_STUDIO_EXPORT bool createDefaultAgvcObject(arp::studio::StudioStore *store,
                                                    const QString &name, qint64 siteId,
                                                    qint64 *objectIdOut, QString *error);

/* 在 StudioStore 中删除指定 AGVC 调节对象及其全部关联参数、虚装置映射和机组行，同事务提交。 */
ARP_AGVC_STUDIO_EXPORT bool deleteAgvcObject(arp::studio::StudioStore *store, qint64 objectId,
                                             QString *error);

}  // namespace agvc
}  // namespace arp

#endif  // ARP_AGVC_REGISTER_STUDIO_H
