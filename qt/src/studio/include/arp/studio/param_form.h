#ifndef ARP_STUDIO_PARAM_FORM_H
#define ARP_STUDIO_PARAM_FORM_H

#include "arp/studio/param_spec.h"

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
 * 参数表单：四列（名称、取值、单位、取值范围），一项一行，编辑 RecordBuffer 里的第一行。
 * 下拉项的取值来自固定选项和数据行（遥信点、厂站、节点名等）。
 * 改动经撤销栈落到副本里，不直接写库；保存由所在的页统一做。
 */
class ParamForm : public QWidget {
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

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void refreshNotice();

private:
    /* 取值一列要放得下内容：表格变窄时先压取值范围一列（悬停看全文），最窄留 8 个字宽。 */
    void fitColumns();

    RecordBuffer *m_buffer;
    ParamFormModel *m_model;
    QTableView *m_view;
    QLabel *m_notice;
};

}  // namespace studio
}  // namespace arp

#endif
