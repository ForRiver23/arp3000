#ifndef ARP_STUDIO_BAY_DIALOGS_H
#define ARP_STUDIO_BAY_DIALOGS_H

#include "arp/studio/export.h"

#include "arp/studio/param_spec.h"
#include "arp/studio/studio_store.h"
#include "unit_model.h"

#include <QDialog>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QTabWidget;
class QTableWidget;

namespace arp {
namespace ui {
class StatusLabel;
}  // namespace ui

namespace studio {

class StudioContext;

/* 信号导入要新增的一个点：点表名和整行（主键由装置页重新编）。 */
struct ImportedPoint {
    QString table;
    RecordRow row;
};

/*
 * 信号导入（对齐 NS3000
 * 的按需导入，在装置页里用）：按这台装置的二次设备模板列出遥测、遥信、遥控、遥脉、
 * 遥设五个页签，每行是模板里的一个点：勾选、点号、状态（可以导入 / 已导入）、测点名（模板原名）、
 * 导入名（缺省「间隔名 测点名」，可改）、MMS
 * 变量名。可以全选、取消全部、按名称筛选，可选所属一次设备。
 * 确定时校验导入名不空、同间隔同类点里不重名，有问题在框里写出、不关对话框。
 * unit 是装置参数里现在的值（UNITID、UNITNAME、SITEID、BAYID、UNITMODELID、NODEALIAID、IEDNAME，
 * 改了还没保存的也算）；imported(表名, 点号) 回答这个点是否已经在装置页的点表里；namesInBay(表名)
 * 给同间隔这类点已有的名称。
 */
class ARP_STUDIO_CORE_EXPORT SignalImportDialog : public QDialog {
public:
    SignalImportDialog(StudioContext *context, const QHash<QString, QString> &unit,
                       const std::function<bool(const QString &, const QString &)> &imported,
                       const std::function<QStringList(const QString &)> &namesInBay,
                       const QVector<ParamChoice> &equips, QWidget *parent);

    /* 当前页签里能导入的点全选或全不选。 */
    void checkAll(bool on);
    /* 一个页签（表名）里能导入的行数与勾了的行数（自检用）。 */
    int importableCount(const QString &table) const;
    /* 按勾选收集要新增的点，校验导入名；不通过时 error 写原因。 */
    bool collect(QString *error);
    QVector<ImportedPoint> points() const { return m_points; }

    void accept() override;

private:
    struct Tab {
        QString table;
        QTableWidget *view;
        GeneratedPoints generated;
    };

    void loadPoints();
    void applyFilter();

    StudioContext *m_context;
    QHash<QString, QString> m_unit;
    std::function<bool(const QString &, const QString &)> m_imported;
    std::function<QStringList(const QString &)> m_namesInBay;
    QComboBox *m_equip;
    QLineEdit *m_filter;
    QTabWidget *m_tabs;
    QLabel *m_note;
    arp::ui::StatusLabel *m_error;
    QList<Tab> m_tabList;
    QVector<ImportedPoint> m_points;
};

/* 一次设备的一次编辑：CFGEQUIP 的列，以及开关、刀闸的位置遥信与关联遥控（为空表示不绑）。 */
struct EquipEdit {
    QHash<QString, QString> values;
    QString stateYx;
    QString control;
};

/*
 * 添加、编辑一次设备（对齐 NS3000
 * 的间隔设备表）：设备类型、调度标识、设备名称（按调度标识和类型建议）、
 * 设备主编号、电压等级、五防设备编号（缺省取调度标识）、关联装置；断路器、隔离开关、接地刀闸这类开关设备另有
 * 位置遥信与关联遥控（只列本间隔的点）。保存时由间隔页在同一次保存里写回 CFGEQUIP.STATEYXID、
 * RTDIGITAL.EQUIPID、RTCONTROL.EQUIPID、RTDIGITAL.LINKCTRLID 四处。
 */
class ARP_STUDIO_CORE_EXPORT EquipDialog : public QDialog {
public:
    EquipDialog(const StudioStore *store, const QVector<ParamChoice> &units,
                const QVector<ParamChoice> &digitals, const QVector<ParamChoice> &controls,
                const EquipEdit &initial, bool editing, QWidget *parent);

    EquipEdit result() const;
    void accept() override;

    /* 这种设备类型（STDEQUIPTYPE.EQUIPTYPENAME）是不是要绑位置和遥控的开关设备。 */
    static bool isSwitchType(const QString &typeName);

private:
    void updateSwitchArea();
    void suggestName();

    const StudioStore *m_store;
    QComboBox *m_type;
    QLineEdit *m_dispLabel;
    QLineEdit *m_name;
    QLineEdit *m_monLabel;
    QComboBox *m_voltage;
    QLineEdit *m_wfNo;
    QComboBox *m_unit;
    QGroupBox *m_switchBox;
    QComboBox *m_stateYx;
    QComboBox *m_control;
    arp::ui::StatusLabel *m_error;
    QString m_lastSuggestion;
};

/* 新建间隔的一次请求：名称、PT、CT 变比（可空）。 */
struct NewBayRequest {
    QString name;
    QString pt;
    QString ct;
};

/*
 * 新建间隔：间隔名称（可含调度编号）、PT 变比、CT 变比。间隔只建间隔（用户
 * 2026-11-25「间隔只创建间隔
 * 间隔内多少设备与设备点表信息均在二次设备内配置」）：装置在「二次设备配置」里建，建时选所属间隔。
 * 确定时查名称不空、本厂站不重名、变比是数。
 */
class ARP_STUDIO_CORE_EXPORT NewBayDialog : public QDialog {
public:
    NewBayDialog(StudioContext *context, const QString &siteId, QWidget *parent);

    NewBayRequest request() const;
    void accept() override;

private:
    StudioContext *m_context;
    QString m_siteId;
    QLineEdit *m_name;
    QLineEdit *m_pt;
    QLineEdit *m_ct;
    arp::ui::StatusLabel *m_error;
};

/* 新建间隔的请求有什么问题（名称空、本厂站重名、变比不是数）；没有问题返回空。 */
ARP_STUDIO_CORE_EXPORT QString newBayProblem(const StudioStore *store, const QString &siteId,
                      const NewBayRequest &request);
/* 建一个间隔（CFGBAY 一行）。 */
ARP_STUDIO_CORE_EXPORT bool createBayRecord(StudioContext *context, const QString &siteId, const NewBayRequest &request,
                     QString *newBayId, QString *error);

/* 模板的点表（按模板号读）；读不到时为空。 */
ARP_STUDIO_CORE_EXPORT QVector<RecordRow> modelPointsOf(const StudioStore *store, const QString &modelId);

}  // namespace studio
}  // namespace arp

#endif
