#ifndef ARP_CANVAS_PICTURE_PAGE_H
#define ARP_CANVAS_PICTURE_PAGE_H

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/scene_edit.h"
#include "arp/studio/config_page.h"

#include <QPointF>
#include <QString>
#include <QStringList>

#include <functional>

class QAction;
class QLineEdit;
class QMenu;
class QTabWidget;
class QToolBar;

namespace arp {
namespace canvas {

class BindingPanel;
class EditorScene;
class EditorView;
class ElementPanel;
class LayerPanel;
class PicturePropsPanel;
class PictureRepository;
class PreviewPanel;
class RulerBar;
class SceneEditor;
class StorePointCatalog;

/*
 * 画面编辑页（pageKey「picture:<PICID>」），docs/ui/studio-frame.md 第 4.2 节。
 * 只用 arp_canvas 一套：数据是 CanvasDocument，修改经 SceneEditor 入撤销栈，画在 EditorScene 上。
 * 属性栏是五个页签：属性、关联、图层、画面、预览。保存时写 PICFILEINFO.QTCONTENT 并自动做关联检查。
 */
class PicturePage : public arp::studio::ConfigPage {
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

    QString pageKey() const override;
    QString pageTitle() const override;
    bool isModified() const override;
    bool save(QString *error) override;
    QUndoStack *undoStack() override;
    QList<QToolBar *> pageToolBars() override;
    QMenu *pageMenu(arp::studio::PageMenu which) override;
    QWidget *propertyWidget() override;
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
    QString insertSymbol(qint64 graId, const QString &label, const QPointF &scenePos);
    /* 查找：名称或绑定点名称包含 text；text 是数字时也按点号找。返回找到的个数并选中它们。 */
    int findElements(const QString &text);
    /* 关联检查，返回问题个数；report 为真时写到信息输出。 */
    int checkAssociations(bool report);

private slots:
    void onEditorChanged();
    void onSelectionChanged();
    void onCursorMoved(const QPointF &scenePos);
    void onNudge(int cellsX, int cellsY);

private:
    void buildActions();
    void buildPanels();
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
    QTabWidget *m_properties;
    ElementPanel *m_elementPanel;
    BindingPanel *m_bindingPanel;
    LayerPanel *m_layerPanel;
    PicturePropsPanel *m_propsPanel;
    PreviewPanel *m_previewPanel;
    QToolBar *m_arrangeBar;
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
    QPointF m_cursor;
    bool m_cursorKnown;
};

}  // namespace canvas
}  // namespace arp

#endif
