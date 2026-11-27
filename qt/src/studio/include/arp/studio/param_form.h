#ifndef ARP_STUDIO_PARAM_FORM_H
#define ARP_STUDIO_PARAM_FORM_H

#include "arp/studio/export.h"

#include "arp/studio/param_spec.h"

#include <QList>
#include <QPair>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QLabel;
class QTableView;
class QUndoStack;

namespace arp {
namespace studio {

class ParamFormModel;
class RecordBuffer;

/*
 * 参数表单：两列（名称、取值），一项一行，编辑 RecordBuffer 里的第一行。
 * 下拉项的取值来自固定选项和数据行（遥信点、厂站、节点名等）；单位与取值范围不单占列，
 * 悬停可看提示，保存时按规则校验并提示。
 * 改动经撤销栈落到副本里，不直接写库；保存由所在的页统一做。
 */
class ARP_STUDIO_CORE_EXPORT ParamForm : public QWidget {
    Q_OBJECT
public:
    ParamForm(RecordBuffer *buffer, const QVector<ParamSpec> &specs, QUndoStack *undo,
              QWidget *parent = nullptr);

    RecordBuffer *buffer() const;
    QTableView *view() const;
    void setEditable(bool editable);
    /* 选中某一列对应的那一项；没有返回 false。 */
    bool focusColumn(const QString &column);
    /* 逐项按列类型、取值范围、地址格式校验。每条是「列名: 原因」。 */
    QStringList problems() const;
    /* 当前选中项（未选时取首项）的字段说明（参数名、列名、当前值、单位、范围、说明），供属性栏展示。 */
    QList<QPair<QString, QString> > currentFieldDetails() const;

private slots:
    void refreshNotice();

private:
    /* 列宽按内容，右边多出来的宽度留空；取值列至少 28 个字宽。 */
    void fitColumns();

    RecordBuffer *m_buffer;
    ParamFormModel *m_model;
    QTableView *m_view;
    QLabel *m_notice;
};

}  // namespace studio
}  // namespace arp

#endif
