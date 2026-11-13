#ifndef ARP_REPORT_REPORT_GRID_MODEL_H
#define ARP_REPORT_REPORT_GRID_MODEL_H

#include "arp/report/report_document.h"

#include <QAbstractTableModel>

namespace arp {
namespace report {

class ReportGridModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Mode { EditMode, RunMode };

    explicit ReportGridModel(QObject *parent = 0);

    void setDocument(ReportDocument *document);
    void setMode(Mode mode);

    int rowCount(const QModelIndex &parent = QModelIndex()) const;
    int columnCount(const QModelIndex &parent = QModelIndex()) const;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole);
    Qt::ItemFlags flags(const QModelIndex &index) const;

    void refresh();

private:
    ReportDocument *m_document;
    Mode m_mode;
};

} // namespace report
} // namespace arp

#endif
