#ifndef ARP_STUDIO_RECORD_DIALOG_H
#define ARP_STUDIO_RECORD_DIALOG_H

#include "arp/studio/studio_store.h"

#include <QDialog>
#include <QVector>

class QLineEdit;

namespace arp {
namespace studio {

/*
 * 一条记录的全部字段，一列一行。已保存的记录主键只读；BLOB 和口令只显示状态。
 * 确定时按字段规则逐列校验，主键查重留给保存时做。
 */
class RecordDialog : public QDialog {
    Q_OBJECT
public:
    RecordDialog(const QString &table, const RecordRow &values, bool existing, bool editable,
                 QWidget *parent = nullptr);

    RecordRow values() const;

private slots:
    void onAccept();

private:
    RecordRow collect() const;

    QString m_table;
    RecordRow m_original;
    RecordRow m_result;
    QVector<QLineEdit *> m_editors;
};

}  // namespace studio
}  // namespace arp

#endif
