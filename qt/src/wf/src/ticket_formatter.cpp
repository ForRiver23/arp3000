#include "arp/wf/ticket_formatter.h"

#include "arp/wf/wf_convention.h"

#include <QStringList>

namespace arp {
namespace wf {

namespace {

const int kDefaultPageRows = 20;

QString formatTime(const QDateTime &dt) {
    return dt.isValid() ? dt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QString();
}

QString executeResultTextOf(qint64 result) {
    if (result == kExecuteResultCompleted) {
        return TicketFormatter::tr("已完成");
    }
    if (result == kExecuteResultAborted) {
        return TicketFormatter::tr("已中止");
    }
    return TicketFormatter::tr("执行中");
}

QString itemResultMark(qint64 operResult) {
    if (operResult == kItemResultDone) {
        return QStringLiteral("√");
    }
    if (operResult == kItemResultFailed) {
        return QStringLiteral("×");
    }
    return QString();
}

QString itemTypeLabel(qint64 executeType) {
    switch (executeType) {
        case kExecuteTypeControl:
            return TicketFormatter::tr("遥控");
        case kExecuteTypeManual:
            return TicketFormatter::tr("人工");
        case kExecuteTypePrompt:
            return TicketFormatter::tr("提示");
        case kExecuteTypeCheck:
            return TicketFormatter::tr("检查");
        case kExecuteTypePlaceSign:
            return TicketFormatter::tr("挂牌");
        case kExecuteTypeRemoveSign:
            return TicketFormatter::tr("摘牌");
        default:
            return QString();
    }
}

QString formatPageNo(int pageIndex, const arp::WFTICKETTEMPLATEPARA *tpl) {
    const qint64 beginNo = (tpl != nullptr && tpl->PAGENOBEGIN > 0) ? tpl->PAGENOBEGIN : 1;
    const qint64 step = (tpl != nullptr && tpl->PAGENOADDPARA > 0) ? tpl->PAGENOADDPARA : 1;
    const qint64 num = beginNo + static_cast<qint64>(pageIndex - 1) * step;
    const int digits =
        (tpl != nullptr && tpl->PAGENODIGIT > 0) ? static_cast<int>(tpl->PAGENODIGIT) : 0;
    const QString prefix = tpl != nullptr ? tpl->PAGENOPREFIX : QString();
    return prefix + QString::number(num).rightJustified(digits, QLatin1Char('0'));
}

QString resolveUpFollow(const arp::WFTICKETTEMPLATEPARA *tpl,
                        const arp::CFGWFTICKETTEMPLATEPARA *cfgPara) {
    if ((tpl != nullptr && tpl->UPFOLLOWPOSPARA < 0) ||
        (cfgPara != nullptr && cfgPara->UPFOLLOWPROP < 0)) {
        return QString();
    }
    if (tpl != nullptr && !tpl->UPFOLLOW.trimmed().isEmpty()) {
        return tpl->UPFOLLOW.trimmed();
    }
    if (cfgPara != nullptr && !cfgPara->UPFOLLOWDESC.trimmed().isEmpty()) {
        return cfgPara->UPFOLLOWDESC.trimmed();
    }
    return TicketFormatter::tr("承上页");
}

QString resolveDownFollow(const arp::WFTICKETTEMPLATEPARA *tpl,
                          const arp::CFGWFTICKETTEMPLATEPARA *cfgPara) {
    if ((tpl != nullptr && tpl->DOWNFOLLOWPOSPARA < 0) ||
        (cfgPara != nullptr && cfgPara->DOWNFOLLOWPROP < 0)) {
        return QString();
    }
    if (tpl != nullptr && !tpl->DOWNFOLLOW.trimmed().isEmpty()) {
        return tpl->DOWNFOLLOW.trimmed();
    }
    if (cfgPara != nullptr && !cfgPara->DOWNFOLLOWDESC.trimmed().isEmpty()) {
        return cfgPara->DOWNFOLLOWDESC.trimmed();
    }
    return TicketFormatter::tr("接下页");
}

bool shouldShowTaskNameOnPage(int pageIndex, const arp::WFTICKETTEMPLATEPARA *tpl,
                              const arp::CFGWFTICKETTEMPLATEPARA *cfgPara) {
    if (pageIndex <= 1) {
        return true;
    }
    if ((tpl != nullptr && tpl->TASKNAMEPARA < 0) ||
        (cfgPara != nullptr && cfgPara->TASKNAMESHOW < 0)) {
        return false;
    }
    return true;
}

}  // namespace

TicketPrintMeta TicketFormatter::metaFromExecution(const arp::WFEXECUTETICKET &exec,
                                                   const QString &ticketNoDisplay,
                                                   const QString &stationName,
                                                   const QString &bayName) {
    TicketPrintMeta meta;
    meta.stationName = stationName;
    meta.bayName = bayName;
    meta.ticketNoDisplay =
        ticketNoDisplay.isEmpty() ? QString::number(exec.TICKETNO) : ticketNoDisplay;
    meta.runMode = exec.RUNMODE;
    meta.operatorName = exec.OPERATOR;
    meta.supervisorName = exec.SUPERVISOR;
    meta.watchName = exec.WATCH;
    meta.startTime = exec.STARTTIME;
    meta.endTime = exec.ENDTIME;
    meta.executeResultText = executeResultTextOf(exec.EXECUTERESULT);
    return meta;
}

TicketPrintMeta TicketFormatter::metaFromHistory(const arp::WFHISTORYTICKET &history,
                                                 const QString &ticketNoDisplay,
                                                 const QString &stationName,
                                                 const QString &bayName) {
    TicketPrintMeta meta;
    meta.stationName = stationName;
    meta.bayName = bayName;
    meta.ticketNoDisplay =
        ticketNoDisplay.isEmpty() ? QString::number(history.TICKETNO) : ticketNoDisplay;
    meta.runMode = history.RUNMODE;
    meta.operatorName = history.OPERATOR;
    meta.supervisorName = history.SUPERVISOR;
    meta.watchName = history.WATCH;
    meta.startTime = history.STARTTIME;
    meta.endTime = history.ENDTIME;
    meta.executeResultText = executeResultTextOf(history.EXECUTERESULT);
    return meta;
}

QList<TicketPrintPage> TicketFormatter::paginate(const Ticket &ticket,
                                                 const arp::WFTICKETTEMPLATEPARA *tpl,
                                                 const arp::CFGWFTICKETTEMPLATEPARA *cfgPara) {
    int rowsPerPage = kDefaultPageRows;
    if (tpl != nullptr) {
        if (tpl->ITEMROWS > 0) {
            rowsPerPage = static_cast<int>(tpl->ITEMROWS);
        } else if (tpl->PAGEROWS > 0) {
            rowsPerPage = static_cast<int>(tpl->PAGEROWS);
        }
    }
    const int totalItems = ticket.items.size();
    const int totalPages = totalItems == 0 ? 1 : (totalItems + rowsPerPage - 1) / rowsPerPage;
    const QString upText = resolveUpFollow(tpl, cfgPara);
    const QString downText = resolveDownFollow(tpl, cfgPara);

    QList<TicketPrintPage> pages;
    pages.reserve(totalPages);
    for (int p = 0; p < totalPages; ++p) {
        TicketPrintPage page;
        page.pageIndex = p + 1;
        page.totalPages = totalPages;
        page.pageNoText = formatPageNo(page.pageIndex, tpl);
        if (p > 0) {
            page.upFollowText = upText;
        }
        if (p + 1 < totalPages) {
            page.downFollowText = downText;
        }
        const int begin = p * rowsPerPage;
        const int end = qMin(begin + rowsPerPage, totalItems);
        for (int i = begin; i < end; ++i) {
            page.items.append(ticket.items.at(i));
        }
        pages.append(page);
    }
    return pages;
}

QString TicketFormatter::formatHtml(const Ticket &ticket, const TicketPrintMeta &meta,
                                    const arp::WFTICKETTEMPLATEPARA *tpl,
                                    const arp::CFGWFTICKETTEMPLATEPARA *cfgPara) {
    const QList<TicketPrintPage> pages = paginate(ticket, tpl, cfgPara);
    const QString title = (tpl != nullptr && !tpl->TEMPLATENAME.trimmed().isEmpty())
                              ? tpl->TEMPLATENAME.trimmed()
                              : tr("电气倒闸操作票");
    QString html;
    html += QStringLiteral(
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
        "<style>"
        "body{font-family:sans-serif;font-size:12px;}"
        ".page{margin-bottom:16px;}"
        "h2{text-align:center;margin:4px 0 8px 0;}"
        "table{width:100%;border-collapse:collapse;}"
        "th,td{border:1px solid #333;padding:4px 6px;vertical-align:top;}"
        ".meta td{border:none;padding:2px 6px;}"
        ".center{text-align:center;}"
        ".follow{font-style:italic;text-align:right;}"
        "</style></head><body>");

    for (int p = 0; p < pages.size(); ++p) {
        const TicketPrintPage &page = pages.at(p);
        // 分页写在除末页外的每一页上：QTextDocument 不认 :last-child，末页后不能多出一张白纸。
        html += (p + 1 < pages.size()
                     ? QStringLiteral("<div class=\"page\" style=\"page-break-after:always\"><h2>")
                     : QStringLiteral("<div class=\"page\"><h2>")) +
                title.toHtmlEscaped() + QStringLiteral("</h2>");
        html += QStringLiteral("<table class=\"meta\"><tr><td>") + tr("站名：") +
                meta.stationName.toHtmlEscaped() + QStringLiteral("</td><td>") + tr("间隔：") +
                meta.bayName.toHtmlEscaped() + QStringLiteral("</td><td>") + tr("编号：") +
                meta.ticketNoDisplay.toHtmlEscaped() + QStringLiteral("</td><td>") + tr("页号：") +
                page.pageNoText.toHtmlEscaped() +
                QStringLiteral(" (%1/%2)</td></tr>").arg(page.pageIndex).arg(page.totalPages);
        const QString taskName =
            shouldShowTaskNameOnPage(page.pageIndex, tpl, cfgPara) ? ticket.head.NAME : QString();
        html += QStringLiteral("<tr><td colspan=\"2\">") + tr("操作任务：") +
                taskName.toHtmlEscaped() + QStringLiteral("</td><td>") + tr("开始时间：") +
                formatTime(meta.startTime).toHtmlEscaped() + QStringLiteral("</td><td>") +
                tr("终了时间：") + formatTime(meta.endTime).toHtmlEscaped() +
                QStringLiteral("</td></tr>");
        // 标准倒闸票的发令、受令一栏：表里没有这几列，印成空格由值班员手填。
        html += QStringLiteral("<tr><td>") + tr("发令人：") + QStringLiteral("________</td><td>") +
                tr("受令人：") + QStringLiteral("________</td><td colspan=\"2\">") +
                tr("发令时间：") + QStringLiteral("____年__月__日__时__分</td></tr></table>");

        html += QStringLiteral("<table><thead><tr><th class=\"center\" style=\"width:8%\">") +
                tr("顺序") + QStringLiteral("</th><th class=\"center\" style=\"width:10%\">") +
                tr("类型") + QStringLiteral("</th><th>") + tr("操作项目") +
                QStringLiteral("</th><th class=\"center\" style=\"width:8%\">") + tr("执行") +
                QStringLiteral("</th><th class=\"center\" style=\"width:20%\">") + tr("时间") +
                QStringLiteral("</th></tr></thead><tbody>");

        if (!page.upFollowText.isEmpty()) {
            html += QStringLiteral("<tr><td colspan=\"5\" class=\"follow\">") +
                    page.upFollowText.toHtmlEscaped() + QStringLiteral("</td></tr>");
        }
        for (int i = 0; i < page.items.size(); ++i) {
            const arp::WFTICKETITEM &item = page.items.at(i);
            html += QStringLiteral("<tr><td class=\"center\">") + QString::number(item.ITEMINDEX) +
                    QStringLiteral("</td><td class=\"center\">") +
                    itemTypeLabel(item.EXECUTETYPE).toHtmlEscaped() + QStringLiteral("</td><td>") +
                    item.OPERTERM.toHtmlEscaped() + QStringLiteral("</td><td class=\"center\">") +
                    itemResultMark(item.OPERRESULT).toHtmlEscaped() +
                    QStringLiteral("</td><td class=\"center\">") +
                    formatTime(item.OPERTIME).toHtmlEscaped() + QStringLiteral("</td></tr>");
        }
        if (!page.downFollowText.isEmpty()) {
            html += QStringLiteral("<tr><td colspan=\"5\" class=\"follow\">") +
                    page.downFollowText.toHtmlEscaped() + QStringLiteral("</td></tr>");
        }
        html += QStringLiteral("</tbody></table>");

        html += QStringLiteral("<table class=\"meta\"><tr><td>") + tr("操作人：") +
                meta.operatorName.toHtmlEscaped() + QStringLiteral("</td><td>") + tr("监护人：") +
                meta.supervisorName.toHtmlEscaped() + QStringLiteral("</td><td>") + tr("值长：") +
                meta.watchName.toHtmlEscaped() + QStringLiteral("</td><td>") + tr("结果：") +
                meta.executeResultText.toHtmlEscaped() + QStringLiteral("</td></tr>");
        html += QStringLiteral("<tr><td colspan=\"4\">") + tr("备注：") +
                QStringLiteral("____________________________________</td></tr></table></div>");
    }
    html += QStringLiteral("</body></html>");
    return html;
}

QString TicketFormatter::formatText(const Ticket &ticket, const TicketPrintMeta &meta,
                                    const arp::WFTICKETTEMPLATEPARA *tpl,
                                    const arp::CFGWFTICKETTEMPLATEPARA *cfgPara) {
    const QList<TicketPrintPage> pages = paginate(ticket, tpl, cfgPara);
    const QString title = (tpl != nullptr && !tpl->TEMPLATENAME.trimmed().isEmpty())
                              ? tpl->TEMPLATENAME.trimmed()
                              : tr("电气倒闸操作票");
    QStringList lines;
    for (int p = 0; p < pages.size(); ++p) {
        const TicketPrintPage &page = pages.at(p);
        lines << QStringLiteral("=== %1 [%2 (%3/%4)] ===")
                     .arg(title, page.pageNoText)
                     .arg(page.pageIndex)
                     .arg(page.totalPages);
        lines << tr("编号：%1  任务：%2  站名：%3  间隔：%4")
                     .arg(meta.ticketNoDisplay, ticket.head.NAME, meta.stationName, meta.bayName);
        if (!page.upFollowText.isEmpty()) {
            lines << QStringLiteral("  [%1]").arg(page.upFollowText);
        }
        for (int i = 0; i < page.items.size(); ++i) {
            const arp::WFTICKETITEM &item = page.items.at(i);
            lines << QStringLiteral("  %1. [%2] %3  %4 %5")
                         .arg(item.ITEMINDEX)
                         .arg(itemTypeLabel(item.EXECUTETYPE), item.OPERTERM,
                              itemResultMark(item.OPERRESULT), formatTime(item.OPERTIME))
                         .trimmed();
        }
        if (!page.downFollowText.isEmpty()) {
            lines << QStringLiteral("  [%1]").arg(page.downFollowText);
        }
        lines << tr("操作人：%1  监护人：%2  值长：%3  结果：%4")
                     .arg(meta.operatorName, meta.supervisorName, meta.watchName,
                          meta.executeResultText);
    }
    return lines.join(QLatin1Char('\n'));
}

}  // namespace wf
}  // namespace arp
