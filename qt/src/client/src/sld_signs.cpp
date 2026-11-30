#include "sld_signs.h"

#include "sign_names.h"

#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

namespace arp {
namespace client {

QHash<qint64, QList<arp::canvas::ElementSignInfo> > signInfoByEquip(const wf::WfConfig &config) {
    QHash<qint64, QList<arp::canvas::ElementSignInfo> > out;
    const QList<arp::HISSIGNDATA> &signs = config.tables().activeSigns;
    for (int i = 0; i < signs.size(); ++i) {
        const arp::HISSIGNDATA &sign = signs.at(i);
        if (sign.EQUIPID <= 0) {
            continue;
        }
        const arp::CFGSIGNMODEL *model = config.findSignModel(sign.MODELID);
        const qint64 ban = model != nullptr ? model->BANTYPE : wf::kSignBanAll;
        arp::canvas::ElementSignInfo info;
        info.ID = sign.ID;
        info.SIGNNAME = signModelName(config, sign.MODELID);
        info.banText = signBanDetail(ban);
        info.shortText = signShortText(ban);
        info.blocking = signBlocking(ban);
        info.BANTYPE = ban;
        info.BANOBJECT = model != nullptr ? model->BANOBJECT : wf::kSignBanObjectEquip;
        info.CREATEPERSON = sign.CREATEPERSON;
        info.CREATETIME = sign.CREATETIME;
        out[sign.EQUIPID].append(info);
    }
    return out;
}

}  // namespace client
}  // namespace arp
