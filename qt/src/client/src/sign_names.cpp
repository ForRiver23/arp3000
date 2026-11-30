#include "sign_names.h"

#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include <QCoreApplication>

namespace arp {
namespace client {

QString signShortText(qint64 BANTYPE) {
    if (BANTYPE == wf::kSignBanNone) {
        return QCoreApplication::translate("arp::client::SignNames", "警示");
    }
    if (BANTYPE == wf::kSignBanClose) {
        return QCoreApplication::translate("arp::client::SignNames", "禁合");
    }
    if (BANTYPE == wf::kSignBanOpen) {
        return QCoreApplication::translate("arp::client::SignNames", "禁分");
    }
    return QCoreApplication::translate("arp::client::SignNames", "禁操");
}

QString signBanDetail(qint64 BANTYPE) {
    if (BANTYPE == wf::kSignBanNone) {
        return QCoreApplication::translate("arp::client::SignNames", "仅提示，不闭锁遥控");
    }
    if (BANTYPE == wf::kSignBanClose) {
        return QCoreApplication::translate("arp::client::SignNames",
                                           "禁止合闸：闭锁合闸遥控与设点");
    }
    if (BANTYPE == wf::kSignBanOpen) {
        return QCoreApplication::translate("arp::client::SignNames", "禁止分闸：闭锁分闸遥控");
    }
    return QCoreApplication::translate("arp::client::SignNames",
                                       "禁止操作：闭锁全部遥控、遥调与设点");
}

QString signScopeText(qint64 BANOBJECT) {
    if (BANOBJECT == wf::kSignBanObjectBay) {
        return QCoreApplication::translate("arp::client::SignNames", "所属间隔");
    }
    if (BANOBJECT == wf::kSignBanObjectSite) {
        return QCoreApplication::translate("arp::client::SignNames", "全站");
    }
    return QCoreApplication::translate("arp::client::SignNames", "本设备");
}

bool signBlocking(qint64 BANTYPE) { return BANTYPE != wf::kSignBanNone; }

QString signTimeText(const QDateTime &time) {
    return time.isValid() ? time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                          : QCoreApplication::translate("arp::client::SignNames", "时间未记");
}

QList<arp::HISSIGNDATA> equipSigns(const wf::WfConfig &config, qint64 EQUIPID) {
    QList<arp::HISSIGNDATA> out;
    const QList<arp::HISSIGNDATA> &all = config.tables().activeSigns;
    for (int i = 0; i < all.size(); ++i) {
        if (EQUIPID > 0 && all.at(i).EQUIPID == EQUIPID) {
            out.append(all.at(i));
        }
    }
    return out;
}

QString signModelName(const wf::WfConfig &config, qint64 MODELID) {
    const arp::CFGSIGNMODEL *model = config.findSignModel(MODELID);
    return model != nullptr && !model->SIGNNAME.trimmed().isEmpty()
               ? model->SIGNNAME.trimmed()
               : QCoreApplication::translate("arp::client::SignNames", "标示牌 %1").arg(MODELID);
}

}  // namespace client
}  // namespace arp
