#ifndef ARP_CANVAS_ELEMENT_DIALOG_H
#define ARP_CANVAS_ELEMENT_DIALOG_H

#include "arp/canvas/studio_export.h"

#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/decision_policy_codec.h"
#include "arp/canvas/voltage_inference.h"
#include "element_profile.h"

#include <QByteArray>
#include <QDialog>
#include <QList>
#include <QSizeF>
#include <QString>

class QAbstractButton;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QTableWidget;
class QToolButton;

namespace arp {
namespace studio {
class StudioContext;
}

namespace canvas {

class CanvasDocument;
class ChartConfigPanel;
class EditorScene;
class SceneEditor;
class StorePointCatalog;
class TableConfigPanel;

/* 属性窗里的三处关联：本图元的关联（设备关联、数据关联……）、隐藏关联、决策关联。 */
enum class LinkSlot { Primary, Hide, Decision };

/*
 * 图元属性窗（双击图元弹出，模态）。标题、页签、分组按图元种类（element_profile.h）：一次设备是「设备」，
 * 遥测显示是「数值量」，照 NS3000 原界面；其余种类同一风格。
 * 窗里改的是一份副本：「应用」把副本作为一条撤销命令写进画面（不关窗），「确定」应用后关窗，「取消」丢掉副本。
 * 关联用「数据库链接」从厂站 → 间隔 → 装置 → 点里选，「取消链接」清掉；路径照 NS3000
 * 写成「表.厂站.间隔.信号.字段」。一次设备的电压等级缺省「自动（按接线）」，下拉第一项显示按接线识别的
 * 结果，选具体等级就是手工指定（voltage_inference.h）。决策页（图符、颜色、背景、显示）编辑同一份四状态策略，存进
 * SYMBOLGRPPOLICYINFO.REMARK（第 2 版编码）： 应用时写进画面内容里的副本，保存画面时写回库。
 */
class ARP_CANVAS_STUDIO_EXPORT ElementDialog : public QDialog {
    Q_OBJECT
public:
    ElementDialog(SceneEditor *editor, EditorScene *scene, StorePointCatalog *catalog,
                  arp::studio::StudioContext *context, const QString &elementId, bool editable,
                  QWidget *parent);

    QString elementId() const;
    const ElementProfile &profile() const;
    QTabWidget *tabs() const;
    /* 曲线、统计图元件的「曲线配置」页；别的图元为空。 */
    ChartConfigPanel *chartPanel() const;
    /* 信号表格的「表格配置」页；别的图元为空。 */
    TableConfigPanel *tablePanel() const;

    /* 把窗里的改动作为一条撤销命令写进画面；没有改动返回 false。 */
    bool apply();
    /* 关联一个点（「数据库链接」选好点后走这里，自检也直接用）。类型不合适时返回 false 并给出原因。
     */
    bool link(LinkSlot slot, PointTableKind kind, qint64 signalId, QString *reason);
    void unlink(LinkSlot slot);
    /* 关联路径，例如 RTDigital.<厂站>.<间隔>.<信号名>.实测值；没有关联时为空串。 */
    QString linkPath(LinkSlot slot) const;
    /* 「数值量」属性组的示例（12.345 和 -12.345 按当前设置的显示）。 */
    QString valueSample(double value) const;

    /* 关联路径的写法（静态，自检也用）。 */
    static QString pathText(const StorePointCatalog *catalog, LinkPath style, PointTableKind kind,
                            qint64 signalId, const QString &fallbackName);

signals:
    /* 「应用」或「确定」写进了画面。 */
    void applied();

private:
    void load();
    void build();
    QWidget *buildBasicTab();
    QWidget *buildDecisionTab(PropertyTab tab);
    QGroupBox *buildDeviceGroup(QWidget *parent);
    QGroupBox *buildValueGroup(QWidget *parent);
    QGroupBox *buildNamingGroup(QWidget *parent);
    QGroupBox *buildGraphicGroup(QWidget *parent);
    QGroupBox *buildTextGroup(QWidget *parent);
    QGroupBox *buildStrokeGroup(QWidget *parent);
    QGroupBox *buildImageGroup(QWidget *parent);
    QGroupBox *buildJumpGroup(QWidget *parent);
    void addWindingRows(QFormLayout *form, QWidget *group);
    QGroupBox *buildDualNetGroup(QWidget *parent);
    QGroupBox *buildGaugeGroup(QWidget *parent);
    void showGaugeAux();
    void fillNetSources();
    void useNetSource(int index);
    void showNetSignals();
    QString digitalText(qint64 signalId) const;
    void fillControlParameters();
    QGroupBox *buildLinkGroup(LinkSlot slot, const QString &title, QWidget *parent);
    QComboBox *voltageCombo(double kv, bool automatic, const QString &noneText,
                            QWidget *parent) const;
    void editStroke();
    void editText();
    void pickSignal(LinkSlot slot);
    void refreshLinks();
    void refreshPlace();
    void showEquip();
    void pickEquip();
    void refreshSample();
    void refreshStates();
    void fitStateColumns(QTableWidget *table);
    void refreshVoltage();
    void collect();
    QList<PointTableKind> kindsFor(LinkSlot slot) const;
    QString decisionRemark() const;

    SceneEditor *m_editor;
    EditorScene *m_scene;
    StorePointCatalog *m_catalog;
    arp::studio::StudioContext *m_context;
    QString m_id;
    bool m_editable;
    ElementProfile m_profile;

    // 副本：图元、它的测点绑定、四状态策略。
    CanvasElement m_element;
    PointBinding m_binding;
    bool m_hasBinding;
    QList<DecisionStateEffect> m_states;
    bool m_statesTouched;
    QSizeF m_size;
    QSizeF m_baseSize;
    bool m_loading;

    QTabWidget *m_tabs;
    ChartConfigPanel *m_chart;
    TableConfigPanel *m_table;
    QPushButton *m_applyButton;
    QLineEdit *m_name;
    QLineEdit *m_site;
    QLineEdit *m_bay;
    // 关联的一次设备（CFGEQUIP）：名称只读，「选择…」「清除」改 m_element.equipId。
    QLineEdit *m_equip;
    // 电压等级：第一项「自动（按接线）」，后面跟着这项按接线识别出的电压；下面一行说明来源和冲突。
    QComboBox *m_voltage;
    QComboBox *m_lowVoltage;
    QLabel *m_voltageHint;
    QLabel *m_lowVoltageHint;
    QCheckBox *m_handcart;
    // 变压器各侧的接线方式：0 高压侧、1 中压侧、2 低压侧；没有这一侧的为空。
    QComboBox *m_windings[3];
    QLineEdit *m_format;
    QComboBox *m_align;
    QLineEdit *m_prefix;
    QLineEdit *m_suffix;
    QCheckBox *m_showPlus;
    QCheckBox *m_showMinus;
    QCheckBox *m_showValue;
    QLabel *m_sample;
    QDoubleSpinBox *m_x;
    QDoubleSpinBox *m_y;
    QDoubleSpinBox *m_width;
    QDoubleSpinBox *m_height;
    QSpinBox *m_opacity;
    QLineEdit *m_text;
    QComboBox *m_textAlign;
    QToolButton *m_lineColor;
    QDoubleSpinBox *m_lineWidth;
    QComboBox *m_lineStyle;
    QCheckBox *m_filled;
    QToolButton *m_fillColor;
    QDoubleSpinBox *m_startAngle;
    QDoubleSpinBox *m_spanAngle;
    QLineEdit *m_image;
    QByteArray m_imageData;
    QComboBox *m_linkType;
    QComboBox *m_target;
    // 双网元件：型号、带出 A/B 网遥信的装置或节点、两路信号的显示。
    struct NetSource {
        QString name;
        QString model;
        qint64 aYxId = 0;
        qint64 bYxId = 0;
    };
    QList<NetSource> m_netSources;
    QLineEdit *m_netModel;
    QComboBox *m_netSource;
    QLineEdit *m_netA;
    QLineEdit *m_netB;
    // 新能源动态元件：辅助遥测的显示、量程。
    QLineEdit *m_gaugeAux;
    QDoubleSpinBox *m_fullScale;
    // 三处关联（LinkSlot 为下标）的路径框和按钮；决策关联在每个决策页各有一份。
    QList<QPlainTextEdit *> m_paths[3];
    QList<QPushButton *> m_connect[3];
    QList<QPushButton *> m_disconnect[3];
    QList<QTableWidget *> m_stateTables;
};

}  // namespace canvas
}  // namespace arp

#endif
