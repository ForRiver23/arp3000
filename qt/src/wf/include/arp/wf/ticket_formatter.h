#ifndef ARP_WF_TICKET_FORMATTER_H
#define ARP_WF_TICKET_FORMATTER_H

#include "arp/wf/export.h"

#include "arp/wf/ticket.h"
#include "arp/operate/wf_types.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QList>
#include <QString>

namespace arp {
namespace wf {

// 操作票票面抬头与签字元数据（来自 WFEXECUTETICKET / WFHISTORYTICKET 或拟票表单）。
struct TicketPrintMeta {
    QString stationName;
    QString bayName;
    QString ticketNoDisplay;
    QString runMode;
    QString operatorName;
    QString supervisorName;
    QString watchName;
    QDateTime startTime;
    QDateTime endTime;
    QString executeResultText;
};

// 按 WFTICKETTEMPLATEPARA / CFGWFTICKETTEMPLATEPARA 分页后的单页票面数据。
struct TicketPrintPage {
    int pageIndex = 1;  // 从 1 起
    int totalPages = 1;
    QString pageNoText;      // 带前缀与补零的页号文字
    QString upFollowText;    // 非首页的「承上页」提示
    QString downFollowText;  // 非末页的「接下页」提示
    QList<arp::WFTICKETITEM> items;
};

// 标准操作票分页与打印格式化器（纯 Qt5::Core，不依赖 Widgets；输出可直接送入 QTextDocument 打印或导 PDF）。
class ARP_WF_EXPORT TicketFormatter {
    Q_DECLARE_TR_FUNCTIONS(arp::wf::TicketFormatter)

public:
    // 从执行票或历史票构造票面元数据。
    static TicketPrintMeta metaFromExecution(const arp::WFEXECUTETICKET &exec,
                                             const QString &ticketNoDisplay,
                                             const QString &stationName = QString(),
                                             const QString &bayName = QString());
    static TicketPrintMeta metaFromHistory(const arp::WFHISTORYTICKET &history,
                                           const QString &ticketNoDisplay,
                                           const QString &stationName = QString(),
                                           const QString &bayName = QString());

    // 按打印模板参数分页（tpl、cfgPara 均可为空，采用合理缺省值：每页 20 项、承上页/接下页）。
    static QList<TicketPrintPage> paginate(const Ticket &ticket,
                                           const arp::WFTICKETTEMPLATEPARA *tpl = nullptr,
                                           const arp::CFGWFTICKETTEMPLATEPARA *cfgPara = nullptr);

    // 渲染可打印 HTML（全部字段经 HTML 转义，适合 QTextDocument::setHtml -> print/PDF）。
    static QString formatHtml(const Ticket &ticket, const TicketPrintMeta &meta,
                              const arp::WFTICKETTEMPLATEPARA *tpl = nullptr,
                              const arp::CFGWFTICKETTEMPLATEPARA *cfgPara = nullptr);

    // 渲染结构化纯文本票面（适合审计留痕、日志与文本导出）。
    static QString formatText(const Ticket &ticket, const TicketPrintMeta &meta,
                              const arp::WFTICKETTEMPLATEPARA *tpl = nullptr,
                              const arp::CFGWFTICKETTEMPLATEPARA *cfgPara = nullptr);
};

}  // namespace wf
}  // namespace arp

#endif
