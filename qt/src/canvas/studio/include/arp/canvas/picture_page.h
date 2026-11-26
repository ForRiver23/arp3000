#ifndef ARP_CANVAS_PICTURE_PAGE_H
#define ARP_CANVAS_PICTURE_PAGE_H

#include "arp/canvas/studio_export.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/element_decision.h"
#include "arp/canvas/scene_edit.h"
#include "arp/canvas/voltage_inference.h"
#include "arp/studio/config_page.h"

#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QStringList>

#include <functional>

class QAction;
class QKeySequence;
class QLineEdit;
class QMenu;
class QToolBar;

namespace arp {
namespace canvas {

class EditorScene;
class EditorView;
class ElementDialog;
class FormatBar;
class LabelDialog;
class LayerPanel;
class PanelDialog;
class PicturePropsDialog;
class PictureRepository;
class PreviewPanel;
class RulerBar;
class SceneEditor;
class StorePointCatalog;

/*
 * 画面编辑页（pageKey「picture:<PICID>」），docs/ui/studio-frame.md 第 4.2 节。
 * 只用 arp_canvas 一套：数据是 CanvasDocument，修改经 SceneEditor 入撤销栈，画在 EditorScene 上。
 * 不占右侧属性栏，画布占满文档区。单击只选中，拖动只移动；双击图元弹出它的属性窗（按种类，模态），
 * 双击空白处弹出画面属性（模态）；「画面」菜单里有图层，打开运行预览时弹出预览点表。
 * 关联可以从左侧「信号」页签把点拖到图元上，也可以在属性窗里「数据库链接」。
 * 保存时写 PICFILEINFO.QTCONTENT 并自动做关联检查。
 */
class ARP_CANVAS_STUDIO_EXPORT PicturePage : public arp::studio::ConfigPage {
    Q_OBJECT
public:
    PicturePage(qint64 picId, arp::studio::StudioContext *context, QWidget *parent = nullptr);
    ~PicturePage() override;

    bool isLoaded() const;
    CanvasDocument *document();
    SceneEditor *editor() const;
    EditorScene *scene() const;
    EditorView *view() const;

    /* 运行预览：打开后画面按运行画法显示，setPreviewValue 给内存数据源里的点设值并立即刷新。 */
    void setPreview(bool on);
    bool isPreviewing() const;
    void setPreviewValue(bool digital, qint64 signalId, double value);

    QStringList selectedElements() const;
    void selectElements(const QStringList &ids);
    /* 选中图元并弹出它的属性窗（双击图元时走这里，模态，不阻塞事件循环）。图元不存在时返回 false。
     */
    bool showElementProperties(const QString &elementId);
    /* 弹出图元名称标注的文字属性窗（双击名称时走这里，模态，不阻塞事件循环）。图元不存在时返回
     * false。 */
    bool showLabelProperties(const QString &elementId);
    /* 弹出画面属性窗（双击空白处、「画面属性…」，模态）和图层窗（「图层…」）。 */
    void showPictureProperties();
    void showLayers();
    /* 自检用：在画面属性窗里把这个文件导入为背景图片（与「导入…」按钮相同，点「应用」才写进画面）。 */
    bool importPictureBackground(const QString &path);
    /* 图元在场景里的外框；不存在时为空矩形。 */
    QRectF elementRect(const QString &elementId) const;

    QString pageKey() const override;
    QString pageTitle() const override;
    bool isModified() const override;
    bool save(QString *error) override;
    QUndoStack *undoStack() override;
    QList<QToolBar *> pageToolBars() override;
    QMenu *pageMenu(arp::studio::PageMenu which) override;
    bool supportsEdit(arp::studio::EditAction action) const override;
    void triggerEdit(arp::studio::EditAction action) override;
    void focusObject(const QString &objectKey) override;
    void runCheck(arp::studio::StudioContext *context) override;
    void setEditable(bool editable) override;
    QString statusHint() const override;

    /* 拖放（也供自检直接调用）：信号、设备、图元放在 scenePos；targetId 非空时关联到这个图元。 */
    bool dropData(const QString &mimeType, const QByteArray &data, const QPointF &scenePos,
                  const QString &targetId);
    /* 插入一个基本图形或图元，放在 scenePos（吸附到网格）。返回新图元 id。 */
    QString insertShape(const QString &shape, const QPointF &scenePos);
    /* 插入图片元件：path 里的图片原样存进画面，按原大（太大时按比例缩小）放在 scenePos。读不出图片时
     * 提示并返回空。插入菜单的「图片」先选文件再调它。 */
    QString insertImage(const QString &path, const QPointF &scenePos);
    /* 选中的图元存成模板，返回模板的 GRAID；没成功返回 0 并写到信息输出。 */
    qint64 saveSelectionAsTemplate(const QString &name);
    /* Ctrl+D：选中的图元原地复制一份（往右下错开一格），返回新图元号。 */
    QStringList duplicateSelection();
    /* 「快捷键一览」的每一行「操作\t按键」。 */
    QStringList shortcutRows() const;
    /* 挂了快捷键的画面页动作（自检用）。 */
    QList<QAction *> shortcutActions() const { return m_shortcutActions; }
    /* 把模板放到画面上，返回放下的第一个图元号；没放成返回空串。 */
    QString insertTemplate(qint64 graId, const QPointF &scenePos);
    QString insertSymbol(qint64 graId, const QString &label, const QPointF &scenePos,
                         double voltageKv = 0.0);
    /* 查找：名称或绑定点名称包含 text；text 是数字时也按点号找。返回找到的个数并选中它们。 */
    int findElements(const QString &text);
    /* 关联检查（含电压等级冲突），返回问题个数；report 为真时写到信息输出，双击一条定位到图元。 */
    int checkAssociations(bool report);
    /* 按接线识别电压等级用的设备电压（CFGEQUIP.VOLTID 解析成千伏）。 */
    const EquipVoltageMap &equipVoltages() const;
    /* 重读设备电压并按接线重新识别一遍；有改动就作为一条撤销记录写进画面。返回改动的图元个数。 */
    int refreshVoltages();

private slots:
    void onEditorChanged();
    void onSelectionChanged();
    void onCursorMoved(const QPointF &scenePos);
    void onNudge(int cellsX, int cellsY);
    /* 编辑画布的右键菜单：属性、文字样式、复制 / 粘贴决策样式、替换装置关联、按间隔复制。 */
    void onContextMenu(const QPoint &screenPos, const QString &elementId);

private:
    void refreshPointNames();
    void bindShortcut(QAction *action, const QKeySequence &key);
    void showShortcuts();
    void buildActions();
    void buildPanels();
    void bindChartToAnalog(const QString &elementId);
    bool dropOnTable(const QString &elementId, PointTableKind kind, qint64 signalId,
                     const QString &signalName);
    bool dropOnDualNet(const QString &elementId, PointTableKind kind, qint64 signalId,
                       const QString &signalName);
    QPointF insertPoint() const;
    QAction *addArrange(QMenu *menu, QToolBar *bar, const QString &text, const std::function<void()> &run);

    qint64 m_picId;
    arp::studio::StudioContext *m_context;
    PictureRepository *m_repository;
    CanvasDocument m_document;
    bool m_loaded;
    SceneEditor *m_editor;
    StorePointCatalog *m_catalog;
    EditorScene *m_scene;
    EditorView *m_view;
    RulerBar *m_hRuler;
    RulerBar *m_vRuler;
    QPointer<ElementDialog> m_elementDialog;
    QPointer<LabelDialog> m_labelDialog;
    LayerPanel *m_layerPanel;
    PanelDialog *m_layerDialog;
    PicturePropsDialog *m_propsDialog;
    PreviewPanel *m_previewPanel;
    PanelDialog *m_previewDialog;
    QToolBar *m_arrangeBar;
    FormatBar *m_formatBar;
    QToolBar *m_drawBar;
    QToolBar *m_viewBar;
    QMenu *m_insertMenu;
    QMenu *m_arrangeMenu;
    QMenu *m_viewMenu;
    QLineEdit *m_find;
    QAction *m_gridAction;
    QAction *m_snapAction;
    QAction *m_rulerAction;
    QAction *m_previewAction;
    QList<QAction *> m_editActions;
    // 挂了快捷键的画面页动作，「快捷键一览」按它列。
    QList<QAction *> m_shortcutActions;
    QPointF m_cursor;
    bool m_cursorKnown;
    EquipVoltageMap m_equipVoltages;
    bool m_voltagesChecked;
    // 右键「复制决策样式」记下的策略（不含信号），「粘贴决策样式」给选中的同组图元。
    ElementDecisionConfig m_decisionClip;
    bool m_hasDecisionClip;
    bool m_suppressSelectionRefresh;
};

}  // namespace canvas
}  // namespace arp

#endif
