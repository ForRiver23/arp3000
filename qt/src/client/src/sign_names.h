#ifndef ARP_CLIENT_SIGN_NAMES_H
#define ARP_CLIENT_SIGN_NAMES_H

#include "arp/operate/sign_types.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace wf {
class WfConfig;
}

namespace client {

/* 安全标示牌在界面上的说法（docs/ui/wf-client.md 第 4 节）。取值约定在 wf_convention.h：
 * CFGSIGNMODEL.BANTYPE 0 仅提示、1 禁合、2 禁分、3 及其余禁操作；
 * BANOBJECT 0 本设备、1 本间隔、2 全站。 */

/* 主接线图角标上的短字：禁合、禁分、禁操、警示。 */
QString signShortText(qint64 BANTYPE);
/* 闭锁说明（挂牌对话框、信息卡）：「禁止合闸：拦合闸遥控与设点」这类一句话。 */
QString signBanDetail(qint64 BANTYPE);
/* 作用范围：本设备、所属间隔、全站。 */
QString signScopeText(qint64 BANOBJECT);
/* 闭锁类（禁合、禁分、全禁）为真，仅提示为假。 */
bool signBlocking(qint64 BANTYPE);
/* 挂牌时间的写法（到秒：同一分钟挂的同名牌要分得开）。 */
QString signTimeText(const QDateTime &time);
/* 挂在这个设备上（HISSIGNDATA.EQUIPID）的全部在挂牌，按 ID 升序，取自五防配置的挂牌快照。 */
QList<arp::HISSIGNDATA> equipSigns(const wf::WfConfig &config, qint64 EQUIPID);
/* 标示牌模板的名称；模板已删时写「标示牌 <MODELID>」。 */
QString signModelName(const wf::WfConfig &config, qint64 MODELID);

}  // namespace client
}  // namespace arp

#endif
