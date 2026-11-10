#ifndef ARP_STUDIO_SEQUENCE_SECTION_H
#define ARP_STUDIO_SEQUENCE_SECTION_H

#include "arp/studio/navigator_section.h"

namespace arp {
namespace studio {

class StudioRegistry;

/*
 * 「程序化操作组态」分区：操作票（SEQCTRLTICKET → 票项 SEQCTRLTICKETITEM）和
 * 设备状态组（SEQDEVSTATUSGROUP → 状态 SEQDEVSTATUS）。
 * 页面键：seq.tickets、seq.ticket:<SEQCTRLTICKETID>、seq.groups、seq.group:<DEVSTATUSGROUPID>。
 */
class SequenceSection : public NavigatorSection {
public:
    QString title() const override;
    QWidget *createWidget(StudioContext *context, QWidget *parent) override;
    QString selectedPageKey(QWidget *widget) const override;
};

void registerSequencePages(StudioRegistry *registry);

}  // namespace studio
}  // namespace arp

#endif
