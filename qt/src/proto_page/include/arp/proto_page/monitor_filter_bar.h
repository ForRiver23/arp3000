#ifndef ARP_PROTO_PAGE_MONITOR_FILTER_BAR_H
#define ARP_PROTO_PAGE_MONITOR_FILTER_BAR_H

#include "arp/proto_page/monitor_view_filter.h"

#include <QList>
#include <QWidget>

class QAction;
class QCheckBox;
class QComboBox;
class QHBoxLayout;
class QSettings;
class QToolButton;

namespace arp {
namespace proto_page {

/*
 * 报文表上方的过滤条（docs/ui/protocol-monitor.md 第 4 节）。第一行：方向、类别（多选）、模块、网、
 * 只看错误、「更多条件」；「更多条件」展开第二行：A网通道、B网通道、A/B网、主备标志、端口打开（选项
 * 写成文字：断开 / 连通、单网 / 双网、A机 / B机、关闭 / 打开）。端口由左边的
 * 端口树选，不在这里。条件改了立即发 filterChanged；给了设置时在本机记住，下次打开沿用。
 */
class MonitorFilterBar : public QWidget {
    Q_OBJECT

public:
    explicit MonitorFilterBar(QWidget *parent = nullptr);

    /* 过滤条管的各项；端口树的选择由页面另填。 */
    MonitorViewFilter filter() const;
    /* 设置不拥有；为空时不记。给了就先读回上次的条件（不发 filterChanged）。 */
    void setSettings(QSettings *settings);
    void setCategoryChecked(MessageCategory category, bool checked);
    void setMoreShown(bool shown);
    bool moreShown() const;

signals:
    void filterChanged();

private:
    QComboBox *addCombo(QHBoxLayout *row, const QString &text, const char *name);
    void fillStatusValues(QComboBox *combo, const QString &zero, const QString &one);
    void refreshCategoryText();
    void onChanged();
    void save() const;
    void restore();

    QComboBox *m_direction;
    QToolButton *m_category;
    QList<QAction *> m_categoryActions;
    QComboBox *m_module;
    QComboBox *m_net;
    QCheckBox *m_onlyErrors;
    QToolButton *m_more;
    QWidget *m_moreRow;
    QComboBox *m_card1;
    QComboBox *m_card2;
    QComboBox *m_doubleNet;
    QComboBox *m_abFlag;
    QComboBox *m_ifOpened;
    QSettings *m_settings;
    bool m_restoring;
};

}  // namespace proto_page
}  // namespace arp

#endif
