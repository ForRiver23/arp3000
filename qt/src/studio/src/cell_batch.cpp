#include "cell_batch.h"

#include "studio_ui.h"

#include <QAbstractItemView>
#include <QAbstractProxyModel>
#include <QComboBox>
#include <QItemSelectionModel>
#include <QList>
#include <QMetaProperty>
#include <QPersistentModelIndex>
#include <QUndoStack>
#include <QVariant>
#include <QWidget>

namespace arp {
namespace studio {

int setCells(QAbstractItemView *view, const QModelIndexList &indexes, const QVariant &value,
             QUndoStack *undo, const QString &macroText) {
    QAbstractItemModel *model = view->model();
    QAbstractProxyModel *proxy = qobject_cast<QAbstractProxyModel *>(model);
    QAbstractItemModel *target = proxy != nullptr ? proxy->sourceModel() : model;
    const QString text = value.toString().trimmed();
    QList<QPersistentModelIndex> cells;
    for (int i = 0; i < indexes.size(); ++i) {
        const QModelIndex index = indexes.at(i);
        // 值没变的格不写：全都没变时不在撤销栈上留一步空操作，页也不标成已修改。
        if (!(model->flags(index) & Qt::ItemIsEditable) ||
            index.data(Qt::EditRole).toString().trimmed() == text) {
            continue;
        }
        cells.append(QPersistentModelIndex(proxy != nullptr ? proxy->mapToSource(index) : index));
    }
    if (cells.size() > 1) {
        undo->beginMacro(macroText.arg(cells.size()));
    }
    int changed = 0;
    for (int i = 0; i < cells.size(); ++i) {
        if (cells.at(i).isValid() && target->setData(cells.at(i), value, Qt::EditRole)) {
            ++changed;
        }
    }
    if (cells.size() > 1) {
        undo->endMacro();
    }
    return changed;
}

int commitToColumnSelection(QAbstractItemView *view, const QModelIndex &edited,
                            const QVariant &value, QUndoStack *undo) {
    QModelIndexList column;
    bool editedSelected = false;
    const QModelIndexList selected = view->selectionModel()->selectedIndexes();
    for (int i = 0; i < selected.size(); ++i) {
        if (selected.at(i).column() == edited.column()) {
            column.append(selected.at(i));
            editedSelected = editedSelected || selected.at(i) == edited;
        }
    }
    if (!editedSelected || column.size() < 2) {
        column = QModelIndexList() << edited;
    }
    const QString title =
        view->model()->headerData(edited.column(), Qt::Horizontal, Qt::DisplayRole).toString();
    return setCells(view, column, value, undo, StudioUi::tr("修改「%1」%2 格").arg(title));
}

QVariant editorValue(QWidget *editor) {
    QComboBox *box = qobject_cast<QComboBox *>(editor);
    if (box != nullptr) {
        return box->currentData().toString();
    }
    const QMetaProperty property = editor->metaObject()->userProperty();
    return property.isValid() ? property.read(editor) : QVariant();
}

}  // namespace studio
}  // namespace arp
