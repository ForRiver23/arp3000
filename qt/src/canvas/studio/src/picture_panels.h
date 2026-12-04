#ifndef ARP_CANVAS_PICTURE_PANELS_H
#define ARP_CANVAS_PICTURE_PANELS_H

#include "arp/canvas/canvas_scene_data.h"
#include "arp/realtime/live_data_source.h"

#include <QByteArray>
#include <QDialog>
#include <QList>
#include <QSize>
#include <QString>
#include <QWidget>

#include <functional>

class QCheckBox;
class QRadioButton;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableView;
class QTableWidget;

namespace arp {
namespace studio {
class StudioContext;
}
namespace ui {
class StatusLabel;
}
}  // namespace arp

namespace arp {
namespace canvas {

/* 读一个图片文件的原样字节（画面背景、图片元件都把导入的图片原样存进画面内容）；size 写图片的像素大小。
 * 读不出图片返回 false。 */
bool readPictureFile(const QString &path, QByteArray *bytes, QSize *size);
/* 图片文件的过滤条件（打开文件框用）。 */
QString pictureFileFilter();

class CanvasDocument;
class ColorButton;
class EditorScene;
class RemapPreviewModel;
class SceneEditor;
class SldRefresher;
class StorePointCatalog;
struct SameModelTemplate;
struct SameModelRemapRow;

/* 图层窗（「画面」菜单的「图层…」）：新建、重命名、删除，显示或隐藏，锁定，把选中图元移到某层，选新图元放哪一层。 */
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

/* 画面属性（双击画面空白处、「画面属性…」）：画面尺寸、背景色、网格间距、网格显示与吸附。
 * 改的是一份副本，commit() 作为一条撤销命令写进画面。 */
class PicturePropsPanel : public QWidget {
public:
    PicturePropsPanel(SceneEditor *editor, EditorScene *scene, QWidget *parent = nullptr);
    /* 从画面重新读副本。 */
    void refresh();
    void setEditable(bool editable);
    /* 副本写进画面；没有改动返回 false。 */
    bool commit();

    /* 自检用：把这个文件作为背景图片导入（与「导入…」按钮相同）。读不出图片返回 false。 */
    bool importBackground(const QString &path);

private:
    void collect();
    void showImageName();

    SceneEditor *m_editor;
    EditorScene *m_scene;
    CanvasPictureProps m_props;
    QList<CanvasLayer> m_layers;
    QDoubleSpinBox *m_width;
    QDoubleSpinBox *m_height;
    ColorButton *m_background;
    QLineEdit *m_imageName;
    QRadioButton *m_fit;
    QComboBox *m_fitMode;
    QRadioButton *m_custom;
    QDoubleSpinBox *m_scaleX;
    QDoubleSpinBox *m_scaleY;
    QSpinBox *m_refresh;
    QCheckBox *m_realtimeCurve;
    QCheckBox *m_allowControl;
    QCheckBox *m_allowSetpoint;
    QCheckBox *m_allowGroundTest;
    QTableWidget *m_layerTable;
    QDoubleSpinBox *m_grid;
    QCheckBox *m_gridVisible;
    QCheckBox *m_snap;
};

/* 画面属性窗：模态，确定、取消、应用；「应用」是一条可撤销的命令，不关窗。 */
class PicturePropsDialog : public QDialog {
public:
    PicturePropsDialog(SceneEditor *editor, EditorScene *scene, QWidget *parent);
    PicturePropsPanel *panel() const;
    /* 从画面重新读一遍再打开（模态，不阻塞事件循环）。 */
    void present(bool editable);

private:
    PicturePropsPanel *m_panel;
    QPushButton *m_apply;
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
    QList<PointBinding> previewPoints() const;
    /* 图元的名称；没有名称时写图元种类，再没有才写图元号。 */
    QString elementTitle(const QString &elementId) const;
    /* 点的完整描述：厂站 / 间隔 / 装置 / 信号名。 */
    QString signalDescription(const PointBinding &binding) const;

    CanvasDocument *m_document;
    EditorScene *m_scene;
    StorePointCatalog *m_catalog;
    arp::realtime::MemoryLiveDataSource m_source;
    SldRefresher *m_refresher;
    QTableWidget *m_table;
    bool m_active;
    bool m_filling;
};

/* 按间隔复制，或原位替换装置关联（rebind 为真，右键「替换装置关联…」）：同型号的设备按点号对上，
 * 先预览缺点，没缺点才能确认。onlyIds 非空时只处理这些图元（右键时是选中的图元）。 */
class SameModelCopyDialog : public QDialog {
public:
    SameModelCopyDialog(SceneEditor *editor, CanvasDocument *document, StorePointCatalog *catalog,
                        QWidget *parent = nullptr, const QStringList &onlyIds = QStringList(),
                        bool rebind = false);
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
    // 状态行按状态色写：出错、缺点红，还不能做的黄，全部对上照常（studio-frame 第 2 节）。
    arp::ui::StatusLabel *m_status;
    QPushButton *m_apply;
    SameModelTemplate *m_template;
    QStringList m_onlyIds;
    bool m_rebind;
};

}  // namespace canvas
}  // namespace arp

#endif
