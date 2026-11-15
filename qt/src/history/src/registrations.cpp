#include "arp/history/registrations.h"

#include "arp/history/history_text.h"

namespace arp {
namespace history {

QString registrationLabel(const HTDAYSTORE &registration) {
    const QString mode =
        registration.STOREMODE == 2 ? HistoryText::tr("秒级") : HistoryText::tr("分钟");
    return HistoryText::tr("%1（%2）").arg(registration.SIGNAME, mode);
}

}  // namespace history
}  // namespace arp
