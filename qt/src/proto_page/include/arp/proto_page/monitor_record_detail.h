#ifndef ARP_PROTO_PAGE_MONITOR_RECORD_DETAIL_H
#define ARP_PROTO_PAGE_MONITOR_RECORD_DETAIL_H

#include "arp/proto_page/aligned_record.h"
#include "arp/proto_page/record_field_parser.h"

#include <QByteArray>
#include <QList>
#include <QWidget>

class QLabel;
class QPlainTextEdit;
class QResizeEvent;
class QSplitter;
class QToolButton;
class QTreeWidget;

namespace arp {
namespace proto_page {

/*
 * 一条报文的解析与原文（docs/ui/protocol-monitor.md 第 2 节右下）：左边解析树，右边十六进制原文
 * （每行 16 字节：偏移、十六进制、字符）。选中解析树里对应原文字节的一项时，原文里那几个字节加底色。
 * 报文监视页下方用一个，双击一行时弹出的小窗里也用一个。
 */
class MonitorRecordDetail : public QWidget {
    Q_OBJECT

public:
    explicit MonitorRecordDetail(QWidget *parent = nullptr);

    /* 字段级解析的来源，不拥有；为空时用 basicFields。 */
    void setFieldParser(const RecordFieldParser *parser);
    void setRecord(const MonitorRecord &record, const QString &portLabel);
    void clear();
    /* 窄窗口时解析与原文上下排。 */
    void setOrientation(Qt::Orientation orientation);

    /* 每行 16 字节的十六进制原文，与原文区写的一样。 */
    static QString hexDump(const QByteArray &raw);
    /* 自检用：选中第 index 个解析项，返回原文区加了底色的字节数。 */
    int selectField(int index);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void highlightBytes(int offset, int length);
    void fitSplit();
    void fitFieldColumns(int availableWidth = -1);
    void updateHexMeta(int offset, int length);

    QSplitter *m_split;
    QTreeWidget *m_fields;
    QPlainTextEdit *m_hex;
    QLabel *m_hexMeta;
    QToolButton *m_copyHex;
    QByteArray m_raw;
    const RecordFieldParser *m_parser;
    QList<ParsedField> m_current;
    int m_highlighted;
};

}  // namespace proto_page
}  // namespace arp

#endif
