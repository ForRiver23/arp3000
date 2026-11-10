#ifndef ARP_CANVAS_WIRING_CANVAS_WIDGET_H
#define ARP_CANVAS_WIRING_CANVAS_WIDGET_H

#include "canvas_db_session.h"
#include "canvas_document.h"
#include "canvas_save_service.h"
#include "canvas_version_channel.h"
#include "layer_list_model.h"
#include "chart_bind_panel.h"
#include "point_bind_panel.h"
#include "same_model_copy_panel.h"
#include "decision_signal_panel.h"
#include "wiring_canvas_view.h"
#include "wiring_scene.h"

#include <QWidget>

class QListView;
class QSplitter;
class QLabel;
class QPushButton;
class QListWidget;
class QListWidgetItem;

namespace arp {
namespace canvas {

class WiringCanvasWidget : public QWidget {
    Q_OBJECT

public:
    explicit WiringCanvasWidget(QWidget *parent = 0);

    void setDocument(CanvasDocument *document);
    CanvasDocument *document() const { return document_; }

    void attachDbSession(ICanvasDbSession *session);
    void loadMockPointTables();

public slots:
    void saveToDatabase();

protected:
    void showEvent(QShowEvent *event);

private slots:
    void onPaletteItemActivated(QListWidgetItem *item);
    void onElementSelectionChanged(const QString &elementId);
    void onSceneMutated();

private:
    void buildUi();
    void refreshCaption();

    CanvasDocument *document_;
    WiringScene *scene_;
    WiringCanvasView *view_;
    LayerListModel *layerModel_;
    QListView *layerView_;
    PointBindPanel *bindPanel_;
    ChartBindPanel *chartBindPanel_;
    SameModelCopyPanel *copyPanel_;
    DecisionSignalPanel *decisionPanel_;
    QListWidget *palette_;
    QLabel *caption_;
    QPushButton *saveButton_;
    QSplitter *splitter_;

    MockCanvasDbSession ownedMockDb_;
    ICanvasDbSession *dbSession_;
    CanvasVersionChannel *versionChannel_;
    CanvasSaveService *saveService_;
    bool useOwnedMockDb_;
    bool splitterSized_;
};

} // namespace canvas
} // namespace arp

#endif
