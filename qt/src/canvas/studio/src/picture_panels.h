#ifndef ARP_CANVAS_PICTURE_PANELS_H
#define ARP_CANVAS_PICTURE_PANELS_H

#include "arp/canvas/canvas_scene_data.h"
#include "arp/realtime/live_data_source.h"

#include <QDialog>
#include <QList>
#include <QWidget>

#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFontComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableView;
class QTableWidget;
class QToolButton;

namespace arp {
namespace studio {
class StudioContext;
}
}  // namespace arp

namespace arp {
namespace canvas {

class CanvasDocument;
class ChartBindPanel;
class EditorScene;
class PointBindPanel;
class RemapPreviewModel;
class SceneEditor;
class SldRefresher;
class StorePointCatalog;
struct SameModelTemplate;
struct SameModelRemapRow;

/* 属性栏「属性」页：选中图元的名称、位置、尺寸、方向、锁定、电压，以及图形样式和遥测显示格式。 */
class ElementPanel : public QWidget {
public:
    ElementPanel(SceneEditor *editor, EditorScene *scene, arp::studio::StudioContext *context,
                 QWidget *parent = nullptr);
    void refresh();
    void setEditable(bool editable);

private:
    void build();
    void apply(const QString &text, const std::function<void(CanvasElement &)> &change);
    void chooseColor(bool fill);
    QString selectedId() const;

    SceneEditor *m_editor;
    EditorScene *m_scene;
    arp::studio::StudioContext *m_context;
    bool m_updating;
    bool m_editable;
    QLabel *m_summary;
    QWidget *m_form;
    QLineEdit *m_label;
    QLabel *m_kind;
    QDoubleSpinBox *m_x;
    QDoubleSpinBox *m_y;
    QDoubleSpinBox *m_width;
    QDoubleSpinBox *m_height;
    QComboBox *m_rotation;
    QCheckBox *m_flipX;
    QCheckBox *m_flipY;
    QCheckBox *m_locked;
    QDoubleSpinBox *m_voltage;
    QCheckBox *m_handcart;
    QToolButton *m_lineColor;
    QDoubleSpinBox *m_lineWidth;
    QComboBox *m_lineStyle;
    QCheckBox *m_filled;
    QToolButton *m_fillColor;
    QFontComboBox *m_font;
    QSpinBox *m_fontSize;
    QCheckBox *m_bold;
    QCheckBox *m_italic;
    QCheckBox *m_underline;
    QComboBox *m_align;
    QLineEdit *m_format;
    QComboBox *m_target;
    QLineEdit *m_image;
};

/*
 * 属性栏「关联」页：当前关联的点（遥测的单位与限值、遥信的合位点与分位点、单点或双点、遥控的控制点），
 * 清除关联，以及并入的 PointBindPanel（按点表选点）、ChartBindPanel（曲线）和「按间隔复制」。
 * 嵌入的面板直接改画面数据，这一页把它们的改动补成一条撤销命令。
 */
class BindingPanel : public QWidget {
public:
    BindingPanel(SceneEditor *editor, EditorScene *scene, CanvasDocument *document, StorePointCatalog *catalog,
                 arp::studio::StudioContext *context, const QString &pageKey, QWidget *parent = nullptr);
    void refresh();
    void setEditable(bool editable);
    /* 把嵌入面板改过的数据作为一条命令入栈。撤销栈在基线之后动过（编辑器自己的修改、撤销、重做）时只重设基线。 */
    void flush();
    /* 以当前数据和撤销栈位置为基线。 */
    void rebase();

private:
    void describe(const QString &elementId);

    SceneEditor *m_editor;
    EditorScene *m_scene;
    CanvasDocument *m_document;
    StorePointCatalog *m_catalog;
    arp::studio::StudioContext *m_context;
    QString m_pageKey;
    QString m_elementId;
    CanvasSceneData m_before;
    int m_index;
    QLabel *m_current;
    QPushButton *m_clear;
    QPushButton *m_copy;
    PointBindPanel *m_points;
    ChartBindPanel *m_chart;
};

/* 属性栏「图层」页：新建、重命名、删除，显示或隐藏，锁定，把选中图元移到某层，选新图元放哪一层。 */
class LayerPanel : public QWidget {
public:
    LayerPanel(SceneEditor *editor, EditorScene *scene, QWidget *parent = nullptr);
    void refresh();
    void setEditable(bool editable);

private:
    QString currentLayerId() const;

    SceneEditor *m_editor;
    EditorScene *m_scene;
    bool m_updating;
    QTableWidget *m_table;
    QList<QPushButton *> m_buttons;
};

/* 属性栏「画面」页：画面尺寸、背景色、网格间距、网格显示与吸附。 */
class PicturePropsPanel : public QWidget {
public:
    PicturePropsPanel(SceneEditor *editor, EditorScene *scene, QWidget *parent = nullptr);
    void refresh();
    void setEditable(bool editable);

private:
    void apply(const std::function<void(CanvasPictureProps &)> &change);

    SceneEditor *m_editor;
    EditorScene *m_scene;
    bool m_updating;
    QDoubleSpinBox *m_width;
    QDoubleSpinBox *m_height;
    QToolButton *m_background;
    QDoubleSpinBox *m_grid;
    QCheckBox *m_gridVisible;
    QCheckBox *m_snap;
};

/*
 * 运行预览：画法同 arp_client（docs/ui/sld-runtime.md 的决策顺序），数据来自内存数据源。
 * 表里列出本画面关联的遥测、遥信，改「值」一列就能看动画。
 */
class PreviewPanel : public QWidget {
public:
    PreviewPanel(CanvasDocument *document, EditorScene *scene, StorePointCatalog *catalog,
                 QWidget *parent = nullptr);
    ~PreviewPanel() override;
    void setActive(bool active);
    bool isActive() const;
    /* 自检用：直接给点设值并立即刷新一次。 */
    void setPointValue(bool digital, qint64 signalId, double value);

private:
    void fillTable();

    CanvasDocument *m_document;
    EditorScene *m_scene;
    StorePointCatalog *m_catalog;
    arp::realtime::MemoryLiveDataSource m_source;
    SldRefresher *m_refresher;
    QTableWidget *m_table;
    QLabel *m_hint;
    bool m_active;
    bool m_filling;
};

/* 按间隔复制：把一个间隔的图元和关联复制到同型号的另一个间隔，点号按装置重映射；复制前预览，缺的映射列出来。 */
class SameModelCopyDialog : public QDialog {
public:
    SameModelCopyDialog(SceneEditor *editor, CanvasDocument *document, StorePointCatalog *catalog,
                        QWidget *parent = nullptr);
    ~SameModelCopyDialog() override;

private:
    void refillTargets();
    void preview();
    void confirm();

    SceneEditor *m_editor;
    CanvasDocument *m_document;
    StorePointCatalog *m_catalog;
    QComboBox *m_source;
    QComboBox *m_target;
    QTableView *m_rows;
    RemapPreviewModel *m_model;
    QLabel *m_status;
    QPushButton *m_apply;
    SameModelTemplate *m_template;
};

}  // namespace canvas
}  // namespace arp

#endif
