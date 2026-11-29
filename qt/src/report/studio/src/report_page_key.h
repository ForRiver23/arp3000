#ifndef ARP_REPORT_REPORT_PAGE_KEY_H
#define ARP_REPORT_REPORT_PAGE_KEY_H

#include <QLatin1String>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace report {

/*
 * 报表组态的页键，前缀都是 report（外框按前缀找工厂）：
 *   report:<REPORTID>                     报表
 *   report:model:<REPORTMODEL.REPORTID>   库里的模板
 *   report:builtin:<REPORTTYPE>           内置模板（没有接库时也能打开来看）
 */
enum class PageKind { Report, Template, BuiltIn, Unknown };

struct PageKey {
    PageKind kind = PageKind::Unknown;
    qint64 id = 0; // 报表、模板的编号，内置模板是周期
};

inline QString reportPageKey(qint64 reportId)
{
    return QStringLiteral("report:%1").arg(reportId);
}

inline QString templatePageKey(qint64 templateId)
{
    return QStringLiteral("report:model:%1").arg(templateId);
}

inline QString builtInPageKey(int reportType)
{
    return QStringLiteral("report:builtin:%1").arg(reportType);
}

inline PageKey parsePageKey(const QString &key)
{
    PageKey parsed;
    if (key.section(QLatin1Char(':'), 0, 0) != QLatin1String("report")) {
        return parsed;
    }
    const QString second = key.section(QLatin1Char(':'), 1, 1);
    bool ok = false;
    if (second == QLatin1String("model") || second == QLatin1String("builtin")) {
        parsed.id = key.section(QLatin1Char(':'), 2, 2).toLongLong(&ok);
        parsed.kind = second == QLatin1String("model") ? PageKind::Template : PageKind::BuiltIn;
    } else {
        parsed.id = second.toLongLong(&ok);
        parsed.kind = PageKind::Report;
    }
    if (!ok || parsed.id <= 0) {
        parsed.kind = PageKind::Unknown;
    }
    return parsed;
}

} // namespace report
} // namespace arp

#endif
