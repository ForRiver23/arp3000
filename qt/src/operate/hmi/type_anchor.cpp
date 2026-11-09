// 让画面、报表、挂牌、用户和系统参数的结构体进入编译，确认能按 C++11 实例化。

#include "picture_types.h"
#include "report_types.h"
#include "sign_types.h"
#include "user_types.h"
#include "sysinfo_types.h"

namespace arp {

qint64 hmiTypeAnchor() {
    qint64 size = 0;
    size += static_cast<qint64>(sizeof(PICFILEINFO));
    size += static_cast<qint64>(sizeof(PICCONTROLINFO));
    size += static_cast<qint64>(sizeof(PICENGINEERINFO));
    size += static_cast<qint64>(sizeof(REPORTINFO));
    size += static_cast<qint64>(sizeof(REPORTINFO1));
    size += static_cast<qint64>(sizeof(REPORTINFOU));
    size += static_cast<qint64>(sizeof(CELLINFO));
    size += static_cast<qint64>(sizeof(CELLINFOU));
    size += static_cast<qint64>(sizeof(CFGSIGNMODEL));
    size += static_cast<qint64>(sizeof(SIGNDATA));
    size += static_cast<qint64>(sizeof(HISSIGNDATA));
    size += static_cast<qint64>(sizeof(CFGSYSUSER));
    size += static_cast<qint64>(sizeof(CFGSYSUSERGROUP));
    size += static_cast<qint64>(sizeof(STDUSERGROUPAUTHORITY));
    size += static_cast<qint64>(sizeof(USERLOGINFO));
    size += static_cast<qint64>(sizeof(SYSINFOTABLE));
    return size;
}

} // namespace arp
