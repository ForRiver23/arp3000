#ifndef ARP_STUDIO_RECORD_DIALOG_H
#define ARP_STUDIO_RECORD_DIALOG_H

#include <QDialog>
#include <QVector>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QWidget;
namespace arp {
namespace studio {

class StudioStore;

class RecordDialog : public QDialog {
    Q_OBJECT
public:
    RecordDialog(StudioStore* store, const QString& table, const QVector<QString>& values,
                 int editIndex, QWidget* parent = nullptr);

    bool submit(QString* error);
    bool committed() const;
    int editIndex() const;
    QVector<QString> values() const;

private slots:
    void onOk();

protected:
    void changeEvent(QEvent* event) override;

private:
    QVector<QString> collect() const;
    void clearSecrets();

    StudioStore* m_store;
    QString m_table;
    int m_editIndex;
    QVector<QString> m_original;
    QVector<QString> m_result;
    bool m_committed;
    QVector<QWidget*> m_editors;
    QVector<QCheckBox*> m_clears;
};


}  // namespace studio
}  // namespace arp

#endif
