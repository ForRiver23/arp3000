#include "commcfg_protocol_delegate.h"

#include <QComboBox>

namespace arp {
namespace commcfg {

CommCfgProtocolDelegate::CommCfgProtocolDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
}

void CommCfgProtocolDelegate::setProtocolOptions(const QStringList &options)
{
    m_options = options;
}

QWidget *CommCfgProtocolDelegate::createEditor(QWidget *parent,
                                               const QStyleOptionViewItem &,
                                               const QModelIndex &) const
{
    QComboBox *box = new QComboBox(parent);
    box->addItems(m_options);
    return box;
}

void CommCfgProtocolDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const
{
    QComboBox *box = qobject_cast<QComboBox *>(editor);
    if (!box) {
        return;
    }
    const int idx = box->findText(index.model()->data(index, Qt::EditRole).toString());
    if (idx >= 0) {
        box->setCurrentIndex(idx);
    }
}

void CommCfgProtocolDelegate::setModelData(QWidget *editor, QAbstractItemModel *model,
                                             const QModelIndex &index) const
{
    QComboBox *box = qobject_cast<QComboBox *>(editor);
    if (!box) {
        return;
    }
    model->setData(index, box->currentText(), Qt::EditRole);
}

} // namespace commcfg
} // namespace arp
