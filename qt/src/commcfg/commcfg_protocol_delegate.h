#ifndef ARP_COMMCFG_PROTOCOL_DELEGATE_H
#define ARP_COMMCFG_PROTOCOL_DELEGATE_H

#include <QStyledItemDelegate>

namespace arp {
namespace commcfg {

class CommCfgProtocolDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    explicit CommCfgProtocolDelegate(QObject *parent = 0);

    void setProtocolOptions(const QStringList &options);

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const;
    void setEditorData(QWidget *editor, const QModelIndex &index) const;
    void setModelData(QWidget *editor, QAbstractItemModel *model,
                      const QModelIndex &index) const;

private:
    QStringList m_options;
};

} // namespace commcfg
} // namespace arp

#endif // ARP_COMMCFG_PROTOCOL_DELEGATE_H
