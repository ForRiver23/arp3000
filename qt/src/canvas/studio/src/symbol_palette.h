#ifndef ARP_CANVAS_SYMBOL_PALETTE_H
#define ARP_CANVAS_SYMBOL_PALETTE_H

#include <QWidget>

class QLineEdit;
class QListWidget;

namespace arp {
namespace studio {
class StudioContext;
}

namespace canvas {

/*
 * 图形组态「模板」页签：图元库。按符号组分段，每个图元一格，格里是图元的预览图，下面是名称，
 * 悬停看全名和 GRAID。格子拖到画布上生成图元。上面的搜索框按名称或 GRAID 筛选。
 * 库里有 SYMBOLGRPINFO、SYMBOLFILEINFO 的行就用库里的，否则用内置目录。
 */
class SymbolPalette : public QWidget {
    Q_OBJECT
public:
    explicit SymbolPalette(arp::studio::StudioContext *context, QWidget *parent = nullptr);

    QListWidget *list() const;
    QLineEdit *searchBox() const;

private:
    void fill(arp::studio::StudioContext *context);
    void applyFilter();

    QLineEdit *m_search;
    QListWidget *m_list;
};

}  // namespace canvas
}  // namespace arp

#endif
