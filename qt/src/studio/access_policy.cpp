#include "access_policy.h"

#include "store.h"
#include "textutil.h"

namespace {

int findRow(const StudioStore* store, const char* table, const char* column, const QString& id) {
    if (store == nullptr) {
        return -1;
    }
    const QString tableName = QString::fromLatin1(table);
    const QString columnName = QString::fromLatin1(column);
    const QString wanted = id.trimmed();
    const int count = store->rowCount(tableName);
    for (int row = 0; row < count; ++row) {
        if (store->cell(tableName, row, columnName).trimmed() == wanted) {
            return row;
        }
    }
    return -1;
}

QString field(const StudioStore* store, const char* table, int row, const char* column) {
    if (store == nullptr || row < 0) {
        return QString();
    }
    return store->cell(QString::fromLatin1(table), row, QString::fromLatin1(column));
}

bool flagOpen(const QString& text) {
    const QString value = text.trimmed();
    if (value.isEmpty() || value == QLatin1String("0")) {
        return false;
    }
    return true;
}

bool allowOn(const QString& text) {
    const QString value = text.trimmed();
    if (value.isEmpty()) {
        return true;
    }
    return value != QLatin1String("0");
}

/*
 * 结构文件没有位定义。这些位置只作为本模块的页面开关，
 * 读的是已有整数 USERAUTHORITY / USERGROUPAUTHORITY / GROUPAUTHORITY，不新增列。
 * 负数（含默认 -1）视为全部功能页打开。
 */
bool maskBit(const QString& text, int bit) {
    bool ok = false;
    const qlonglong value = text.trimmed().toLongLong(&ok);
    if (!ok || bit < 0 || bit > 60) {
        return false;
    }
    if (value < 0) {
        return true;
    }
    const qlonglong flag = static_cast<qlonglong>(1) << bit;
    return (value & flag) != 0;
}

const int kBitPrimary = 0;
const int kBitPoints = 1;
const int kBitPorts = 2;
const int kBitNodes = 3;
const int kBitUsers = 4;
const int kBitDatabase = 5;

void grantPage(MenuGrant* grant, int page, bool visible, bool writable) {
    if (grant == nullptr || page < 0 || page >= kStudioPageCount) {
        return;
    }
    grant->pages[page].visible = visible;
    grant->pages[page].writable = writable;
}

}  // namespace

QString studioPageTitle(int page) {
    static const char* titles[] = {
        "一次设备",
        "四遥点表",
        "前置端口",
        "节点与主备",
        "报文监视",
        "用户",
        "权限",
        "数据库"
    };
    if (page < 0 || page >= kStudioPageCount) {
        return QString();
    }
    return zh(titles[page]);
}

MenuGrant resolveMenu(const StudioStore* store, const QString& personId) {
    MenuGrant grant;
    const int user = findRow(store, "CFGSYSUSER", "PERSONID", personId);
    if (user < 0) {
        return grant;
    }
    grant.loggedIn = true;
    grant.personId = field(store, "CFGSYSUSER", user, "PERSONID");
    grant.personName = field(store, "CFGSYSUSER", user, "PERSONNAME");

    const QString groupId = field(store, "CFGSYSUSER", user, "USERGROUPID");
    const int group = findRow(store, "CFGSYSUSERGROUP", "ID", groupId);
    const bool sameAuthority = group >= 0 && flagOpen(field(store, "CFGSYSUSERGROUP", group, "SAMEAUTHORITY"));
    const bool superGroup = group >= 0 && flagOpen(field(store, "CFGSYSUSERGROUP", group, "SUPERUSERGROUP"));

    /*
     * 缺口：MONITORAUTHORITYBASE、MONITORAUTHORITYEXPAND、WFAUTHORITY、
     * WFAUTHORITYBASE、WFAUTHORITYEXPAND 在现场还可对应到站、间隔、点。
     * 本模块只判断这些整数是否为 0，用来开关页面，不按对象过滤树或表格。
     * 不新建 ACL 表，也不做组态保存和主备库同步。
     */
    QString mask;
    QString allowOper;
    QString allowMon;
    QString wf;
    QString wfBase;
    QString wfExpand;
    QString monitorBase;
    QString monitorExpand;
    if (sameAuthority && group >= 0) {
        mask = field(store, "CFGSYSUSERGROUP", group, "USERGROUPAUTHORITY");
        if (!flagOpen(mask)) {
            const int standard = findRow(store, "STDUSERGROUPAUTHORITY", "USERGROUPID", groupId);
            if (standard >= 0) {
                mask = field(store, "STDUSERGROUPAUTHORITY", standard, "GROUPAUTHORITY");
            }
        }
        allowOper = field(store, "CFGSYSUSERGROUP", group, "ALLOWOPER");
        allowMon = field(store, "CFGSYSUSERGROUP", group, "ALLOWMON");
        wf = field(store, "CFGSYSUSERGROUP", group, "WFAUTHORITY");
        wfBase = field(store, "CFGSYSUSERGROUP", group, "WFAUTHORITYBASE");
        wfExpand = field(store, "CFGSYSUSERGROUP", group, "WFAUTHORITYEXPAND");
        monitorBase = field(store, "CFGSYSUSERGROUP", group, "MONITORAUTHORITYBASE");
        monitorExpand = field(store, "CFGSYSUSERGROUP", group, "MONITORAUTHORITYEXPAND");
    } else {
        mask = field(store, "CFGSYSUSER", user, "USERAUTHORITY");
        allowOper = field(store, "CFGSYSUSER", user, "ALLOWOPER");
        allowMon = field(store, "CFGSYSUSER", user, "ALLOWMON");
        wf = field(store, "CFGSYSUSER", user, "WFAUTHORITY");
        wfBase = field(store, "CFGSYSUSER", user, "WFAUTHORITYBASE");
        wfExpand = field(store, "CFGSYSUSER", user, "WFAUTHORITYEXPAND");
        monitorBase = field(store, "CFGSYSUSER", user, "MONITORAUTHORITYBASE");
        monitorExpand = field(store, "CFGSYSUSER", user, "MONITORAUTHORITYEXPAND");
    }

    if (superGroup) {
        for (int page = 0; page < kStudioPageCount; ++page) {
            grantPage(&grant, page, true, true);
        }
        grantPage(&grant, PageMessages, true, false);
        grantPage(&grant, PageAccess, true, false);
        return grant;
    }

    const bool oper = allowOn(allowOper);
    const bool mon = allowOn(allowMon);
    const bool wfOn = flagOpen(wf) || flagOpen(wfBase) || flagOpen(wfExpand);
    const bool monitorOn = flagOpen(monitorBase) || flagOpen(monitorExpand);
    const bool primary = maskBit(mask, kBitPrimary) || wfOn;
    const bool points = maskBit(mask, kBitPoints) || (monitorOn && mon);
    const bool ports = maskBit(mask, kBitPorts);
    const bool nodes = maskBit(mask, kBitNodes);
    const bool users = maskBit(mask, kBitUsers);
    const bool database = maskBit(mask, kBitDatabase);
    const bool messages = mon && monitorOn;

    grantPage(&grant, PagePrimary, primary, primary && oper);
    grantPage(&grant, PagePoints, points, points && oper);
    grantPage(&grant, PagePorts, ports, ports && oper);
    grantPage(&grant, PageNodes, nodes, nodes && oper);
    grantPage(&grant, PageMessages, messages, false);
    grantPage(&grant, PageUsers, users, users && oper);
    grantPage(&grant, PageAccess, true, false);
    grantPage(&grant, PageDatabase, database, database && oper);
    return grant;
}
