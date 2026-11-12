#ifndef ARP_STUDIO_TABLE_PAGE_H
#define ARP_STUDIO_TABLE_PAGE_H

#include "selection.h"

#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;
class QTableView;
class QTabWidget;
namespace arp {
namespace studio {

class RecordDialog;
class RecordModel;
class StudioStore;

class TablePage : public QWidget {
    Q_OBJECT
public:
    TablePage(StudioStore* store, const QString& table, int filterMode, QWidget* parent = nullptr);

    void setContext(const AssetSelection& selection, const UnitScope& scope);
    void setWritable(bool writable);
    bool isWritable() const;
    QString tableName() const;
    RecordModel* model() const;
    bool commitDialog(RecordDialog* dialog, QString* error);

public slots:
    /* 组态工具的「编辑」菜单和常用工具条也转到这三个动作。 */
    void onAdd();
    void onEdit();
    void onRemove();

private slots:
    void onStoreChanged();

protected:
    void changeEvent(QEvent* event) override;

private:
    int currentSource() const;
    void reselect(int source);
    void updateCount();
    void applyDefaults(QVector<QString>* row) const;

    StudioStore* m_store;
    QString m_table;
    int m_mode;
    bool m_writable;
    AssetSelection m_selection;
    UnitScope m_scope;
    RecordModel* m_model;
    QTableView* m_view;
    QLabel* m_count;
    QPushButton* m_add;
    QPushButton* m_edit;
    QPushButton* m_remove;
};

class PageSet : public QWidget {
    Q_OBJECT
public:
    PageSet(const QString& hint, QWidget* parent = nullptr);

    TablePage* addTable(StudioStore* store, const QString& table, int filterMode);
    void setContext(const AssetSelection& selection, const UnitScope& scope);
    void setWritable(bool writable);
    void setHint(const QString& hint);
    TablePage* currentTable() const;

signals:
    void currentTableChanged();

protected:
    void changeEvent(QEvent* event) override;

private:
    QLabel* m_hint;
    QTabWidget* m_tabs;
    QVector<TablePage*> m_pages;
};


}  // namespace studio
}  // namespace arp

#endif
