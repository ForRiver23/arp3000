#ifndef ARP_STUDIO_NAVIGATOR_TREE_H
#define ARP_STUDIO_NAVIGATOR_TREE_H

#include <QByteArray>
#include <QHash>
#include <QSet>
#include <QString>
#include <QWidget>

class QLineEdit;
class QPoint;
class QTreeWidget;
class QTreeWidgetItem;

namespace arp {
namespace studio {

class StudioContext;

/*
 * 导航分区里的一棵树：上面是搜索框（按名称或编号筛选），下面是树。
 * 节点可以带 pageKey：双击或回车时经 StudioContext::requestOpen 打开。
 * 节点也可以带拖放数据（信号、设备、图元），拖到画面编辑器上。
 * 重建树时用 beginRebuild / endRebuild 保住展开状态和选中的节点。
 */
class NavigatorTree : public QWidget {
    Q_OBJECT
public:
    explicit NavigatorTree(StudioContext *context, QWidget *parent = nullptr);

    QTreeWidget *tree() const;
    QTreeWidgetItem *addNode(QTreeWidgetItem *parent, const QString &text,
                             const QString &pageKey = QString(),
                             const QString &nodeKey = QString());
    void setDragData(QTreeWidgetItem *item, const QString &mimeType, const QByteArray &data);

    static QString pageKeyOf(const QTreeWidgetItem *item);
    /* 节点的标识：没给 nodeKey 时就是 pageKey，再没有就是从根到它的文字路径。 */
    static QString nodeKeyOf(const QTreeWidgetItem *item);
    QString selectedPageKey() const;
    QTreeWidgetItem *findNode(const QString &nodeKey) const;
    bool selectNode(const QString &nodeKey);

    void beginRebuild();
    void endRebuild();
    void setSearchPlaceholder(const QString &text);
    QLineEdit *searchBox() const;

signals:
    void contextMenuRequested(QTreeWidgetItem *item, const QPoint &globalPos);
    void currentNodeChanged(QTreeWidgetItem *item);

private slots:
    void onActivated(QTreeWidgetItem *item, int column);
    void applyFilter();

private:
    StudioContext *m_context;
    QTreeWidget *m_tree;
    QLineEdit *m_search;
    QSet<QString> m_expanded;
    QString m_selected;
    int m_rebuildDepth;
};

}  // namespace studio
}  // namespace arp

#endif
