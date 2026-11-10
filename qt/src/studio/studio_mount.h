#ifndef ARP_STUDIO_MOUNT_H
#define ARP_STUDIO_MOUNT_H

class QWidget;
namespace arp {
namespace studio {


/* Navigation slots. Full pages live in the sibling libraries.
 * When a target is linked, the slot embeds it. Otherwise it shows a mount note.
 * arp_dbmaint: qt/src/dbmaint, target arp_dbmaint, dbmaint_page.h, arp::dbmaint::DbMaintPage.
 * arp_realtime: qt/src/realtime, target arp_realtime, realtime_page.h, arp::realtime::RealtimePage.
 * This shell does not implement those pages or the six realtime tabs.
 */
QWidget* createMessageMount(QWidget* parent);
QWidget* createPortMount(QWidget* parent);
QWidget* createDatabaseMount(QWidget* parent);
QWidget* createDbMaintMount(QWidget* parent);
QWidget* createRealtimeMount(QWidget* parent);


}  // namespace studio
}  // namespace arp

#endif
