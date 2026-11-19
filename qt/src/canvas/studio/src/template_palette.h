#ifndef ARP_CANVAS_TEMPLATE_PALETTE_H
#define ARP_CANVAS_TEMPLATE_PALETTE_H

#include <QPixmap>
#include <QSize>
#include <QWidget>

class QLabel;
class QListWidget;

namespace arp {
namespace studio {
class StudioContext;
}
}  // namespace arp

namespace arp {
namespace canvas {

class TemplateRepository;
struct TemplateEntry;

/*
 * 组态导航「模板」页签（用户 2026-11-17「模板有其他用途」「需要允许自行使用基础图元组合图元」）：
 * 列出自己用基本图形组合的模板图元，每个一块黑底预览图加名称；拖到画面上整组放下；右键改名、删除。
 * 模板在画面上选中图形后右键「存为模板…」生成。
 */
class TemplatePalette : public QWidget {
    Q_OBJECT
public:
    TemplatePalette(arp::studio::StudioContext *context, QWidget *parent = nullptr);

    QListWidget *list() const;
    /* 模板内容画成预览图：黑底（同编辑画布），按内容的外框缩进图里。 */
    static QPixmap preview(const TemplateEntry &entry, const QSize &size);

private:
    void refill();
    void showMenu(const QPoint &pos);
    void renameAt(int row);
    void removeAt(int row);

    arp::studio::StudioContext *m_context;
    TemplateRepository *m_repository;
    QLabel *m_hint;
    QListWidget *m_list;
};

}  // namespace canvas
}  // namespace arp

#endif
