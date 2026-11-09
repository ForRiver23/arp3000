#ifndef COMMCFG_HEADER_VIEW_H
#define COMMCFG_HEADER_VIEW_H

#include <QHeaderView>
#include <QVector>

namespace commcfg {

/* 表头按列名全文换行，不省略成 PORT… / PARANET…。
   面板够宽时把多余宽度摊到各列；不够时保持可读列宽并出现横向滚动条。 */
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

#endif // COMMCFG_HEADER_VIEW_H
