#ifndef ARP_PROTO_PAGE_MONITOR_TABLE_MODEL_H
#define ARP_PROTO_PAGE_MONITOR_TABLE_MODEL_H

#include "arp/proto_page/aligned_record.h"

#include <QAbstractTableModel>

namespace arp {
namespace proto_page {

class PortDirectory;

/*
 * 报文表（docs/ui/protocol-monitor.md 第 3 节）。前六列是常看的：时间、方向、端口、类别、解析、长度；
 * 后面的模块和双网通道六项（照原值列出，见 DualNetChannel）缺省隐藏，表头右键勾选显示。
 * 十六进制原文不占列，在下方的原文区。
 * 时间只写时刻，第一条和跨日的第一条带日期；方向分收、发两种字色；解析失败的整行用提醒底色，
 * 行尾一个告警小标。
 */
class MonitorTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column {
        kColTime = 0,
        kColDirection,
        kColPort,
        kColCategory,
        kColParse,
        kColLength,
        kColModule,
        kColDoubleNet,
        kColAbFlag,
        kColCard1Status,
        kColCard2Status,
        kColBoundNet,
        kColIfOpened,
        kColCount
    };

    explicit MonitorTableModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

    /* 端口名的来源，不拥有；为空时端口列写「端口 编号」。 */
    void setPortDirectory(const PortDirectory *directory);
    void replaceRecords(const MonitorRecordList &records);
    void appendRecords(const MonitorRecordList &records);
    MonitorRecord recordAt(int row) const;
    const MonitorRecordList &records() const;

    QString displayText(int row, int column) const;
    /* 缺省隐藏的列：模块和双网通道六项（docs/ui/protocol-monitor.md 第 8 节第 1 条的缺省）。 */
    static bool hiddenByDefault(int column);

private:
    bool startsNewDay(int row) const;

    MonitorRecordList m_records;
    const PortDirectory *m_directory;
};

}  // namespace proto_page
}  // namespace arp

#endif
