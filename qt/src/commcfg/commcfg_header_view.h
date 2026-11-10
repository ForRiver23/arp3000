#ifndef ARP_COMMCFG_HEADER_VIEW_H
#define ARP_COMMCFG_HEADER_VIEW_H

#include <QHeaderView>
#include <QVector>

namespace arp {
namespace commcfg {

/* 表头只画中文 DisplayRole。列宽至少容下全文；面板够宽时摊开，不够才横向滚动。 */
class CommCfgHeaderView : public QHeaderView
{
    Q_OBJECT

public:
    explicit CommCfgHeaderView(QWidget *parent = 0);

public slots:
    void applyColumnPolicy();

protected:
    void paintSection(QPainter *painter, const QRect &rect, int logicalIndex) const;
    void resizeEvent(QResizeEvent *event);

private slots:
    void enforceMinimum(int logicalIndex, int oldSize, int newSize);

private:
    int availableWidth() const;
    int horizontalPad() const;
    int verticalPad() const;

    bool m_applying;
    QVector<int> m_minWidths;
};

} // namespace commcfg
} // namespace arp

#endif // ARP_COMMCFG_HEADER_VIEW_H
