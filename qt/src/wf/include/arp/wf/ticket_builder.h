#ifndef ARP_WF_TICKET_BUILDER_H
#define ARP_WF_TICKET_BUILDER_H

#include "arp/wf/export.h"

#include "arp/operate/wf_types.h"

#include <QCoreApplication>
#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace arp {
namespace wf {

class WfConfig;

// 开票：在主接线图上点设备、选分或合，展开成票项。
//  - 术语：设备类型的缺省术语 CFGWFDEFAULTOPERTERM（EQUIPTYPEID = CFGEQUIP.EQUIPTYPE、OPERTYPE），
//    该设备有专用术语 CFGWFEQUIPOPERTERM（EQUIPID、OPERTERMID）时用专用的；
//  - 链接定义 CFGWFLINKDEFINE（EQUIPID、OPERTERMID）的 OPERINSERTBEFORE、OPERINSERTAFTER 展开成
//    插在操作项前、后的人工项；
//  - 操作项的状态遥信取 CFGEQUIP.STATEYXID；该遥信有对应遥控时是遥控项，否则是人工项。
// 取值约定见 wf_convention.h。
class ARP_WF_EXPORT TicketBuilder {
    Q_DECLARE_TR_FUNCTIONS(arp::wf::TicketBuilder)

public:
    explicit TicketBuilder(const WfConfig *config);

    // 把一次操作的票项接在 items 末尾（ITEMINDEX 接着编）。设备不存在时返回假。
    bool appendOperation(qint64 EQUIPID, qint64 OPERTYPE, QList<arp::WFTICKETITEM> *items,
                         QString *error) const;
    // 接一个人工项、提示项或检查项（YXID、OPERTYPE 只对检查项有意义）。
    void appendItem(qint64 EXECUTETYPE, const QString &OPERTERM, qint64 YXID, qint64 OPERTYPE,
                    QList<arp::WFTICKETITEM> *items) const;
    // 接一个自动挂牌项（EXECUTETYPE = kExecuteTypePlaceSign，OPERTYPE = MODELID）。
    bool appendPlaceSign(qint64 EQUIPID, qint64 MODELID, QList<arp::WFTICKETITEM> *items,
                         QString *error) const;
    // 接一个自动摘牌项（EXECUTETYPE = kExecuteTypeRemoveSign，OPERTYPE = MODELID，0 为摘除全部牌）。
    bool appendRemoveSign(qint64 EQUIPID, qint64 MODELID, QList<arp::WFTICKETITEM> *items,
                          QString *error) const;

    // 操作项的文字（已按列宽截断）。
    QString termOf(qint64 EQUIPID, qint64 OPERTYPE) const;
    // 设备的缺省术语行；没有时返回空指针。
    const arp::CFGWFDEFAULTOPERTERM *defaultTermOf(qint64 EQUIPID, qint64 OPERTYPE) const;
    // 链接定义的插入项文字。
    QStringList insertsBefore(qint64 EQUIPID, qint64 OPERTYPE) const;
    QStringList insertsAfter(qint64 EQUIPID, qint64 OPERTYPE) const;

private:
    const arp::CFGWFLINKDEFINE *linkOf(qint64 EQUIPID, qint64 OPERTYPE) const;

    const WfConfig *m_config;
};

// 把票项重新从 1 编号（删项、插项之后用）。
ARP_WF_EXPORT void renumberItems(QList<arp::WFTICKETITEM> *items);

}  // namespace wf
}  // namespace arp

#endif
