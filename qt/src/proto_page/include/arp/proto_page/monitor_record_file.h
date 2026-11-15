#ifndef ARP_PROTO_PAGE_MONITOR_RECORD_FILE_H
#define ARP_PROTO_PAGE_MONITOR_RECORD_FILE_H

#include "arp/proto_page/aligned_record.h"

#include <QCoreApplication>
#include <QString>

namespace arp {
namespace proto_page {

class PortDirectory;

/*
 * 报文的保存与读回（docs/ui/protocol-monitor.md 第 5 节；第 8 节第 3 条的缺省：用自己的格式）。
 *
 * 文本格式（UTF-8，LF）：开头几行以 # 起头的说明，之后每条报文两行——
 *   第一行用制表符分隔：时间（本机时间 yyyy-MM-dd HH:mm:ss.zzz）、方向（接收 / 发送）、模块、
 *   端口编号（CFGCOMMPORT.PORTID，没有时空着）、端口名、类别、解析状态（正常 / 解析失败）、解析；
 *   第二行是十六进制原文（空格分隔的大写两位）。
 * 方向、模块、类别、解析状态写 proto_debug 的固定名称，不随界面语言变，读回时按它们认。
 * 只有这一种文本格式能读回（打开文件）；CSV 只给表格软件看，UTF-8 带 BOM、CRLF 行尾。
 */
class MonitorRecordFile {
    Q_DECLARE_TR_FUNCTIONS(arp::proto_page::MonitorRecordFile)

public:
    static bool writeText(const QString &path, const MonitorRecordList &records,
                          const PortDirectory *directory, QString *error);
    static bool writeCsv(const QString &path, const MonitorRecordList &records,
                         const PortDirectory *directory, QString *error);
    /* 读回 writeText 写的文件；有一行不认识就整份不读，error 写第几行。 */
    static bool readText(const QString &path, MonitorRecordList *records, QString *error);
};

}  // namespace proto_page
}  // namespace arp

#endif
