#ifndef ARP_CANVAS_POINT_BIND_PANEL_H
#define ARP_CANVAS_POINT_BIND_PANEL_H

#include "arp/canvas/export.h"

#include "signal_point_records.h"

#include <QAbstractTableModel>
#include <QWidget>

class QComboBox;
class QTableView;
class QPushButton;
class QLabel;

namespace arp {
namespace canvas {

class CanvasDocument;
class WiringScene;

enum class PickerHeaderMode {
    Point,
    AnalogDisplay,
    ControlShape,
    Setpoint,
    Status
};

class ARP_CANVAS_EXPORT PointPickerModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit PointPickerModel(QObject *parent = 0);

    void setAnalogRows(const QList<RtAnalogRow> &rows);
    void setDigitalRows(const QList<RtDigitalRow> &rows);
    void setControlRows(const QList<RtControlRow> &rows);
    void setPowerRows(const QList<RtPowerRow> &rows);
    void setSetRows(const QList<ArpSetRow> &rows);
    void setStatusRows(const QList<StatusColumnRow> &rows);
    void setRemoteLocalLock(qint64 lockValue);

    void setTableKind(PointTableKind kind);
    PointTableKind tableKind() const { return kind_; }
    void setHeaderMode(PickerHeaderMode mode);
    void setDigitalFilter(bool restrictToOne, qint64 yxSignalId);
    void setSetpointOnly(bool setpointOnly);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

    bool fetchSelection(int row, PointTableKind *kind, qint64 *signalId, QString *signalName, qint64 *pointId) const;
    bool fetchEquipMeta(int row, qint64 *equipId, qint64 *unitId, qint64 *unitModelId) const;

private:
    int mappedRow(int viewRow) const;
    const StatusColumnRow *statusAt(int viewRow) const;
    int statusCount() const;

    PointTableKind kind_;
    PickerHeaderMode headerMode_;
    bool restrictDigital_;
    qint64 digitalFilterId_;
    bool setpointOnly_;
    qint64 remoteLocalLock_;
    QList<RtAnalogRow> analog_;
    QList<RtDigitalRow> digital_;
    QList<RtControlRow> control_;
    QList<RtPowerRow> power_;
    QList<ArpSetRow> set_;
    QList<StatusColumnRow> status_;
};

class ARP_CANVAS_EXPORT PointBindPanel : public QWidget {
    Q_OBJECT

public:
    explicit PointBindPanel(QWidget *parent = 0);

    void setDocument(CanvasDocument *document);
    void setScene(WiringScene *scene);
    void setPointTables(const QList<RtAnalogRow> &analog,
                        const QList<RtDigitalRow> &digital,
                        const QList<RtControlRow> &control,
                        const QList<RtPowerRow> &power,
                        const QList<ArpSetRow> &set);
    void setSymbolBindContext(const QList<StatusColumnRow> &status, const SysInfoBindSnapshot &sysInfo);

    void setSelectedElementId(const QString &elementId);

signals:
    void bindingApplied(const QString &elementId);

private slots:
    void onTableKindChanged(int index);
    void onApplyBinding();
    void onClearBinding();
    void onPickerCurrentChanged(const QModelIndex &current, const QModelIndex &previous);

private:
    void applySymbolMode();
    void refreshBindingLabel();
    void refreshHint();
    void addKindItem(const QString &text, PointTableKind kind);
    qint64 selectedGraId() const;

    CanvasDocument *document_;
    WiringScene *scene_;
    QString selectedElementId_;
    qint64 selectedGraId_;
    SysInfoBindSnapshot sysInfo_;
    QString baseHint_;
    PointPickerModel *pickerModel_;
    QComboBox *tableKindCombo_;
    QTableView *tableView_;
    QLabel *currentBindingLabel_;
    QLabel *hintLabel_;
    QPushButton *applyButton_;
    QPushButton *clearButton_;
};

} // namespace canvas
} // namespace arp

#endif
