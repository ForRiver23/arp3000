#ifndef QUICK_EDIT_WINDOW_H
#define QUICK_EDIT_WINDOW_H

#include "draw_repository.h"

#include <QMainWindow>
#include <QModelIndex>

class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QResizeEvent;
class QShowEvent;
class QTableView;
class QToolButton;
class DiagramCanvas;

class QuickEditWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit QuickEditWindow(arp_db::Session& session, QWidget* parent = 0);
    bool smoke(QString* error);

private slots:
    void onSave();
    void onReload();
    void onPictureChanged(const QModelIndex& current, const QModelIndex& previous);
    void onElementChanged(const QModelIndex& current, const QModelIndex& previous);
    void onSymbolChanged(int index);
    void onSigTypeChanged(int index);
    void onPointChanged(int index);
    void onLibraryActivated(QListWidgetItem* item);
    void onCanvasActivated(int elemId);
    void onCanvasMoved(int elemId, int x, int y);
    void onMetaEdited();
    void onWriteLogToggled(bool open);

protected:
    void showEvent(QShowEvent* event);
    void resizeEvent(QResizeEvent* event);

private:
    class PictureModel;
    class ElementModel;

    void buildUi();
    void packSplitters();
    void reloadViews();
    void showPicture(int row);
    void showElement(int row);
    void clearElementForm();
    void refillPoints(int sigType, int signalId);
    void refillAttributes();
    void stashAttributes();
    void stashElement();
    void refreshElementRow();
    void refreshCanvas();
    void rebuildLibrary();
    void refreshChoiceTips();
    void setStatus(const QString& text, const QString& role);
    void appendTrace(const std::vector<draw::ExecTrace>& trace);
    bool collect(draw::SaveRequest* request, QString* error);

    arp_db::Session& session_;
    draw::DrawRepository repo_;
    PictureModel* pictureModel_;
    ElementModel* elementModel_;
    QTableView* pictureView_;
    QTableView* elementView_;
    QListWidget* library_;
    DiagramCanvas* canvas_;
    QLabel* picNameLabel_;
    QLabel* fileNameLabel_;
    QLabel* siteLabel_;
    QLineEdit* remarkEdit_;
    QLineEdit* typeEdit_;
    QLineEdit* versionEdit_;
    QComboBox* symbolCombo_;
    QComboBox* sigCombo_;
    QComboBox* pointCombo_;
    QFormLayout* attrForm_;
    QPlainTextEdit* logView_;
    QToolButton* logToggle_;
    QLabel* statusLabel_;
    draw::PictureRow editing_;
    std::vector<draw::PointUpdate> pending_;
    bool havePicture_;
    int pictureRow_;
    int elementRow_;
    bool filling_;
    bool reloading_;
    bool dirty_;
    bool splitPacked_;
    int shownSig_;
    int shownSignal_;
};

#endif
