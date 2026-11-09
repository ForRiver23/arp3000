#include "quick_edit_window.h"

#include "diagram_canvas.h"
#include "symbol_kind.h"
#include "symbol_painter.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSizePolicy>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableView>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include <cstring>
#include <map>
#include <set>

namespace {

// 外层滚动区的 sizeHint 跟分割条走，避免 QScrollArea 默认把建议尺寸截小。
class ContentScrollArea : public QScrollArea {
public:
    explicit ContentScrollArea(QWidget* parent) : QScrollArea(parent) {}

    QSize sizeHint() const override {
        QWidget* inner = widget();
        if (!inner) {
            return QScrollArea::sizeHint();
        }
        const int frame = frameWidth() * 2;
        return inner->sizeHint() + QSize(frame, frame);
    }
};

// resizeColumnsToContents 只按表头定宽。列宽取表头、单元格 sizeHint 和正文里的较大值，之后不随视口收缩。
void fitTableColumns(QTableView* view) {
    if (!view || !view->model()) {
        return;
    }
    QHeaderView* header = view->horizontalHeader();
    if (!header) {
        return;
    }
    header->setStretchLastSection(false);
    header->setSectionResizeMode(QHeaderView::Interactive);
    view->resizeColumnsToContents();
    const QFontMetrics headerMetrics(header->font());
    const QFontMetrics cellMetrics(view->font());
    const int columns = view->model()->columnCount();
    const int rows = view->model()->rowCount();
    for (int column = 0; column < columns; ++column) {
        const QString title = view->model()->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
        int width = headerMetrics.horizontalAdvance(title) + 16;
        for (int row = 0; row < rows; ++row) {
            const QString text = view->model()->data(view->model()->index(row, column), Qt::DisplayRole).toString();
            const int textWidth = cellMetrics.horizontalAdvance(text) + 16;
            if (textWidth > width) {
                width = textWidth;
            }
        }
        const int current = header->sectionSize(column);
        if (current > width) {
            width = current;
        }
        if (width < header->minimumSectionSize()) {
            width = header->minimumSectionSize();
        }
        header->resizeSection(column, width);
    }
}

void widenSymbolLibrary(QListWidget* library) {
    if (!library) {
        return;
    }
    library->ensurePolished();
    const QFontMetrics metrics(library->font());
    const int iconWidth = library->iconSize().width();
    int content = 0;
    for (int row = 0; row < library->count(); ++row) {
        QListWidgetItem* item = library->item(row);
        if (!item) {
            continue;
        }
        int width = metrics.horizontalAdvance(item->text()) + iconWidth + 16;
        if (library->model()) {
            const int hinted = library->sizeHintForIndex(library->model()->index(row, 0)).width();
            if (hinted > width) {
                width = hinted;
            }
        }
        if (width > content) {
            content = width;
        }
    }
    int chrome = library->frameWidth() * 2 + library->spacing() * 2;
    if (library->verticalScrollBar()) {
        const int bar = library->verticalScrollBar()->sizeHint().width();
        if (bar > 0) {
            chrome += bar;
        }
    }
    if (content > 0) {
        library->setMinimumWidth(content + chrome);
    }
}

void raiseSplitMinimum(QSplitter* outer) {
    if (!outer || outer->count() < 3) {
        return;
    }
    QListWidget* library = outer->findChild<QListWidget*>("symbolLibrary");
    QSplitter* left = qobject_cast<QSplitter*>(outer->widget(0));
    if (library && left) {
        int extra = 0;
        QWidget* pane = library->parentWidget();
        if (pane && pane->layout()) {
            extra = pane->layout()->contentsMargins().left() + pane->layout()->contentsMargins().right();
        }
        int need = library->minimumWidth() + extra;
        const int hint = left->minimumSizeHint().width();
        if (hint > need) {
            need = hint;
        }
        if (need > left->minimumWidth()) {
            left->setMinimumWidth(need);
        }
    }
    int width = outer->handleWidth() * (outer->count() - 1);
    if (width < 6 * (outer->count() - 1)) {
        width = 6 * (outer->count() - 1);
    }
    for (int i = 0; i < outer->count(); ++i) {
        QWidget* pane = outer->widget(i);
        if (pane) {
            width += pane->minimumWidth();
        }
    }
    if (width > outer->minimumWidth()) {
        outer->setMinimumWidth(width);
    }
}

void tightenLayout(QLayout* layout, int margin, int spacing) {
    if (!layout) {
        return;
    }
    layout->setContentsMargins(margin, margin, margin, margin);
    layout->setSpacing(spacing);
}

void tightenForm(QFormLayout* form) {
    if (!form) {
        return;
    }
    form->setContentsMargins(6, 8, 6, 2);
    form->setHorizontalSpacing(6);
    form->setVerticalSpacing(2);
}

void packVertical(QSplitter* split, int topPercent) {
    if (!split || split->count() != 2 || split->height() < 80) {
        return;
    }
    const int total = split->height() - split->handleWidth();
    if (total < 80) {
        return;
    }
    int top = total * topPercent / 100;
    int bottom = total - top;
    if (bottom < 72) {
        bottom = 72;
        top = total - bottom;
    }
    if (top < 72) {
        top = 72;
    }
    QList<int> sizes;
    sizes << top << bottom;
    split->setSizes(sizes);
}

int pictureColumnWidth(QTableView* picture) {
    if (!picture || !picture->model()) {
        return 0;
    }
    int columns = picture->frameWidth() * 2 + 8;
    if (picture->verticalScrollBar()) {
        columns += picture->verticalScrollBar()->sizeHint().width();
    }
    for (int column = 0; column < picture->model()->columnCount(); ++column) {
        columns += picture->columnWidth(column);
    }
    return columns;
}

void pinFormTextWidth(QWidget* formHost) {
    const QList<QLabel*> labels = formHost->findChildren<QLabel*>();
    for (int i = 0; i < labels.size(); ++i) {
        QLabel* label = labels.at(i);
        if (!label || label->text().isEmpty() || label->wordWrap()) {
            continue;
        }
        const int textWidth = QFontMetrics(label->font()).horizontalAdvance(label->text());
        const int floor = qMax(textWidth, label->minimumSizeHint().width());
        if (floor > label->minimumWidth()) {
            label->setMinimumWidth(floor);
        }
    }
    const QList<QLineEdit*> edits = formHost->findChildren<QLineEdit*>();
    for (int i = 0; i < edits.size(); ++i) {
        QLineEdit* edit = edits.at(i);
        if (!edit) {
            continue;
        }
        const int floor = qMax(edit->sizeHint().width(), edit->minimumSizeHint().width());
        if (floor > edit->minimumWidth()) {
            edit->setMinimumWidth(floor);
        }
    }
    const QList<QComboBox*> combos = formHost->findChildren<QComboBox*>();
    for (int i = 0; i < combos.size(); ++i) {
        QComboBox* combo = combos.at(i);
        if (!combo) {
            continue;
        }
        const int floor = qMax(combo->sizeHint().width(), combo->minimumSizeHint().width());
        if (floor > combo->minimumWidth()) {
            combo->setMinimumWidth(floor);
        }
    }
    const QList<QGroupBox*> boxes = formHost->findChildren<QGroupBox*>();
    for (int i = 0; i < boxes.size(); ++i) {
        QGroupBox* box = boxes.at(i);
        if (!box || box->title().isEmpty()) {
            continue;
        }
        const int textWidth = QFontMetrics(box->font()).horizontalAdvance(box->title()) + 16;
        const int floor = qMax(textWidth, box->minimumSizeHint().width());
        if (floor > box->minimumWidth()) {
            box->setMinimumWidth(floor);
        }
    }
}

void fitAttributeHost(QScrollArea* scroll) {
    if (!scroll) {
        return;
    }
    QWidget* formHost = scroll->widget();
    if (!formHost) {
        return;
    }
    pinFormTextWidth(formHost);
    formHost->setMinimumSize(0, 0);
    if (QLayout* layout = formHost->layout()) {
        layout->invalidate();
        layout->activate();
    }
    formHost->adjustSize();
    QSize hint = formHost->sizeHint();
    const QSize minHint = formHost->minimumSizeHint();
    if (minHint.width() > hint.width()) {
        hint.setWidth(minHint.width());
    }
    if (minHint.height() > hint.height()) {
        hint.setHeight(minHint.height());
    }
    if (hint.width() < 1 || hint.height() < 1) {
        return;
    }
    formHost->setMinimumSize(hint);
    formHost->resize(hint);
}

bool attributeLabelOk(QWidget* host, QScrollArea* scroll, const QString& text) {
    if (!host || !scroll) {
        return false;
    }
    QWidget* target = 0;
    const QList<QLabel*> labels = host->findChildren<QLabel*>();
    for (int i = 0; i < labels.size(); ++i) {
        if (labels.at(i) && labels.at(i)->text() == text) {
            target = labels.at(i);
            break;
        }
    }
    if (!target) {
        const QList<QGroupBox*> boxes = host->findChildren<QGroupBox*>();
        for (int i = 0; i < boxes.size(); ++i) {
            if (boxes.at(i) && boxes.at(i)->title() == text) {
                target = boxes.at(i);
                break;
            }
        }
    }
    if (!target) {
        return false;
    }
    const QFontMetrics metrics(target->font());
    if (target->width() > 0 && target->width() >= metrics.horizontalAdvance(text)) {
        return true;
    }
    if (target->width() <= 0 || target->height() <= 0) {
        return false;
    }
    const QPoint pos = target->mapTo(host, QPoint(0, 0));
    const QSize hostSize = host->size();
    if (pos.x() < 0 || pos.y() < 0 || pos.x() >= hostSize.width() || pos.y() >= hostSize.height()) {
        return false;
    }
    const int viewW = scroll->viewport()->width();
    const int viewH = scroll->viewport()->height();
    const int maxX = scroll->horizontalScrollBar()->maximum();
    const int maxY = scroll->verticalScrollBar()->maximum();
    const bool reachX = pos.x() <= maxX + qMax(viewW, 1) - 1;
    const bool reachY = pos.y() <= maxY + qMax(viewH, 1) - 1;
    return reachX && reachY;
}

QString utf8(const char* text) {
    return QString::fromUtf8(text ? text : "");
}

QString utf8(const std::string& text) {
    return QString::fromUtf8(text.c_str());
}

struct ElementDisplay {
    int elemId;
    int signalId;
    QString symbol;
    QString sig;
    QString point;
    QString name;
    bool bound;
};

ElementDisplay make_display(const draw::ElementBind& element, const draw::DrawRepository& repo) {
    ElementDisplay display;
    display.elemId = element.elemId;
    display.signalId = element.signalId;
    display.bound = element.sigType != draw::SigNone && element.signalId != 0;
    const draw::SymbolRow* symbol = repo.symbol(element.graId);
    display.symbol = symbol ? utf8(symbol->graName) : QuickEditWindow::tr("未识别");
    display.sig = QuickEditWindow::tr(draw::sig_type_name(element.sigType));
    const draw::PointRow* point = repo.point(element.sigType, element.signalId);
    if (point) {
        display.point = QString::number(point->pointId);
        display.name = utf8(point->name);
    } else if (!display.bound) {
        display.point = QString();
        display.name = QuickEditWindow::tr("未绑定");
    } else {
        display.point = QString();
        display.name = QuickEditWindow::tr("测点不在点表");
    }
    return display;
}

QString attributeCaption(const char* column) {
    if (!column) {
        return QuickEditWindow::tr("属性");
    }
    if (std::strcmp(column, "YCSIGNALNAME") == 0 || std::strcmp(column, "YXSIGNALNAME") == 0 ||
        std::strcmp(column, "CTRLSIGNALNAME") == 0 || std::strcmp(column, "YSSIGNALNAME") == 0) {
        return QuickEditWindow::tr("测点名称");
    }
    if (std::strcmp(column, "POINTID") == 0) {
        return QuickEditWindow::tr("点号");
    }
    if (std::strcmp(column, "SCALE") == 0) {
        return QuickEditWindow::tr("系数");
    }
    if (std::strcmp(column, "ALARMTOP") == 0) {
        return QuickEditWindow::tr("上限");
    }
    if (std::strcmp(column, "ALARMBOTTOM") == 0) {
        return QuickEditWindow::tr("下限");
    }
    if (std::strcmp(column, "ALARMFLASHFLAG") == 0) {
        return QuickEditWindow::tr("告警闪烁");
    }
    if (std::strcmp(column, "TIMESPARA") == 0) {
        return QuickEditWindow::tr("乘系数");
    }
    if (std::strcmp(column, "ADDPARA") == 0) {
        return QuickEditWindow::tr("加系数");
    }
    if (std::strcmp(column, "SCOPE") == 0) {
        return QuickEditWindow::tr("量程");
    }
    if (std::strcmp(column, "YCPROPERTYNAME") == 0) {
        return QuickEditWindow::tr("属性名");
    }
    if (std::strcmp(column, "LINKCTRLID") == 0) {
        return QuickEditWindow::tr("关联遥控");
    }
    if (std::strcmp(column, "LINKYSID") == 0) {
        return QuickEditWindow::tr("关联遥设");
    }
    if (std::strcmp(column, "ALARMFLAGOPEN") == 0) {
        return QuickEditWindow::tr("分告警");
    }
    if (std::strcmp(column, "ALARMFLAGCLOSE") == 0) {
        return QuickEditWindow::tr("合告警");
    }
    if (std::strcmp(column, "ALWAYSONOFF") == 0) {
        return QuickEditWindow::tr("常合常分");
    }
    if (std::strcmp(column, "CLOSEPOINTID") == 0) {
        return QuickEditWindow::tr("合点号");
    }
    if (std::strcmp(column, "OPENPOINTID") == 0 || std::strcmp(column, "TRIPPOINTID") == 0) {
        return QuickEditWindow::tr("分点号");
    }
    if (std::strcmp(column, "STOPPOINTID") == 0) {
        return QuickEditWindow::tr("停点号");
    }
    if (std::strcmp(column, "SETTINGVALUE") == 0) {
        return QuickEditWindow::tr("设定值");
    }
    if (std::strcmp(column, "CONTROLTYPE") == 0) {
        return QuickEditWindow::tr("控制类型");
    }
    if (std::strcmp(column, "NEEDCHECKSTATE") == 0) {
        return QuickEditWindow::tr("检状态");
    }
    if (std::strcmp(column, "OPERTYPE") == 0) {
        return QuickEditWindow::tr("操作类型");
    }
    if (std::strcmp(column, "NEEDCHECKVALUE") == 0) {
        return QuickEditWindow::tr("核对值");
    }
    if (std::strcmp(column, "SEQINNODE") == 0) {
        return QuickEditWindow::tr("节点序号");
    }
    if (std::strcmp(column, "CHANNELTYPE") == 0) {
        return QuickEditWindow::tr("通道类型");
    }
    return QuickEditWindow::tr("属性");
}

bool captionLooksLikeColumn(const QString& text) {
    if (text.isEmpty()) {
        return false;
    }
    for (int i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        const bool upper = ch.isLetter() && ch.unicode() < 128 && ch.isUpper();
        if (!upper && ch != QLatin1Char('_') && !ch.isDigit()) {
            return false;
        }
    }
    return true;
}

QString brief_sql(const std::string& sql) {
    QString text = utf8(sql);
    int hex = text.indexOf("HEXTORAW");
    if (hex >= 0) {
        text = text.left(hex + 9) + "...";
    }
    if (text.size() > 220) {
        text = text.left(220) + "...";
    }
    return text;
}

bool render_symbol_sheet(QString* error) {
    const int kinds = 18;
    QImage sheet(6 * 150, 3 * 190, QImage::Format_ARGB32);
    sheet.fill(Qt::white);
    QPainter sheetPainter(&sheet);
    std::set<quint64> seen;
    for (int kind = 1; kind <= kinds; ++kind) {
        QImage tile(140, 150, QImage::Format_ARGB32);
        tile.fill(Qt::white);
        QPainter painter(&tile);
        draw::SymbolPainter::paint(&painter, QRectF(10, 8, 120, 120), kind);
        painter.end();
        int dark = 0;
        quint64 sum = 1469598103934665603ULL;
        for (int y = 0; y < tile.height(); ++y) {
            for (int x = 0; x < tile.width(); ++x) {
                if (qGray(tile.pixel(x, y)) < 180) {
                    ++dark;
                    sum = sum * 1315423911ULL + static_cast<unsigned int>(x + y * 17 + kind);
                }
            }
        }
        if (dark < 20) {
            if (error) {
                *error = QuickEditWindow::tr("图元 %1 没有画出符号").arg(kind);
            }
            return false;
        }
        if (!seen.insert(sum).second) {
            if (error) {
                *error = QuickEditWindow::tr("图元 %1 与其他符号重复").arg(kind);
            }
            return false;
        }
        int col = (kind - 1) % 6;
        int row = (kind - 1) / 6;
        sheetPainter.drawImage(col * 150 + 5, row * 190 + 5, tile);
    }
    sheetPainter.end();
    const QString path = "/tmp/arp-draw-symbols.png";
    if (!sheet.save(path)) {
        if (error) {
            *error = QuickEditWindow::tr("符号图没有写出");
        }
        return false;
    }
    return true;
}

}

class QuickEditWindow::PictureModel : public QAbstractTableModel {
public:
    explicit PictureModel(QObject* parent) : QAbstractTableModel(parent) {}

    void resetRows(const std::vector<draw::PictureRow>& rows) {
        beginResetModel();
        rows_ = rows;
        endResetModel();
    }

    int rowCount(const QModelIndex& parent = QModelIndex()) const {
        if (parent.isValid()) {
            return 0;
        }
        return static_cast<int>(rows_.size());
    }

    int columnCount(const QModelIndex& parent = QModelIndex()) const {
        if (parent.isValid()) {
            return 0;
        }
        return 6;
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
            return QVariant();
        }
        switch (section) {
        case 0:
            return QuickEditWindow::tr("画面号");
        case 1:
            return QuickEditWindow::tr("画面名");
        case 2:
            return QuickEditWindow::tr("类型");
        case 3:
            return QuickEditWindow::tr("备注");
        case 4:
            return QuickEditWindow::tr("版本");
        case 5:
            return QuickEditWindow::tr("站号");
        default:
            return QVariant();
        }
    }

    QVariant data(const QModelIndex& index, int role) const {
        if (!index.isValid() || index.row() >= rowCount()) {
            return QVariant();
        }
        const draw::PictureRow& row = rows_[index.row()];
        if (role == Qt::TextAlignmentRole) {
            return int(Qt::AlignVCenter | Qt::AlignLeft);
        }
        if (role != Qt::DisplayRole) {
            return QVariant();
        }
        switch (index.column()) {
        case 0:
            return row.picId;
        case 1:
            return utf8(row.picName);
        case 2:
            return row.scenePicType;
        case 3:
            return utf8(row.remark);
        case 4:
            return utf8(row.picVersion);
        case 5:
            return row.siteId;
        default:
            return QVariant();
        }
    }

private:
    std::vector<draw::PictureRow> rows_;
};

class QuickEditWindow::ElementModel : public QAbstractTableModel {
public:
    explicit ElementModel(QObject* parent) : QAbstractTableModel(parent) {}

    void resetRows(const std::vector<ElementDisplay>& rows) {
        beginResetModel();
        rows_ = rows;
        endResetModel();
    }

    void setDisplay(int row, const ElementDisplay& display) {
        if (row < 0 || row >= static_cast<int>(rows_.size())) {
            return;
        }
        rows_[row] = display;
        emit dataChanged(index(row, 0), index(row, columnCount() - 1));
    }

    int signalId(int row) const {
        if (row < 0 || row >= static_cast<int>(rows_.size())) {
            return 0;
        }
        return rows_[row].signalId;
    }

    int elemId(int row) const {
        if (row < 0 || row >= static_cast<int>(rows_.size())) {
            return 0;
        }
        return rows_[row].elemId;
    }

    int rowCount(const QModelIndex& parent = QModelIndex()) const {
        if (parent.isValid()) {
            return 0;
        }
        return static_cast<int>(rows_.size());
    }

    int columnCount(const QModelIndex& parent = QModelIndex()) const {
        if (parent.isValid()) {
            return 0;
        }
        return 6;
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
            return QVariant();
        }
        switch (section) {
        case 0:
            return QuickEditWindow::tr("序号");
        case 1:
            return QuickEditWindow::tr("图元");
        case 2:
            return QuickEditWindow::tr("四遥");
        case 3:
            return QuickEditWindow::tr("信号");
        case 4:
            return QuickEditWindow::tr("点号");
        case 5:
            return QuickEditWindow::tr("名称");
        default:
            return QVariant();
        }
    }

    QVariant data(const QModelIndex& index, int role) const {
        if (!index.isValid() || index.row() >= rowCount()) {
            return QVariant();
        }
        const ElementDisplay& row = rows_[index.row()];
        if (role == Qt::ForegroundRole && !row.bound) {
            return QColor("#8a6d1d");
        }
        if (role == Qt::TextAlignmentRole) {
            return int(Qt::AlignVCenter | Qt::AlignLeft);
        }
        if (role != Qt::DisplayRole) {
            return QVariant();
        }
        switch (index.column()) {
        case 0:
            return row.elemId;
        case 1:
            return row.symbol;
        case 2:
            return row.sig;
        case 3:
            return row.bound ? QVariant(row.signalId) : QVariant(QuickEditWindow::tr("—"));
        case 4:
            return row.point;
        case 5:
            return row.name;
        default:
            return QVariant();
        }
    }

private:
    std::vector<ElementDisplay> rows_;
};

QuickEditWindow::QuickEditWindow(arp_db::Session& session, QWidget* parent)
    : QMainWindow(parent),
      session_(session),
      repo_(session),
      pictureModel_(0),
      elementModel_(0),
      pictureView_(0),
      elementView_(0),
      library_(0),
      canvas_(0),
      picNameLabel_(0),
      fileNameLabel_(0),
      siteLabel_(0),
      remarkEdit_(0),
      typeEdit_(0),
      versionEdit_(0),
      symbolCombo_(0),
      sigCombo_(0),
      pointCombo_(0),
      attrForm_(0),
      logView_(0),
      statusLabel_(0),
      havePicture_(false),
      pictureRow_(-1),
      elementRow_(-1),
      filling_(false),
      reloading_(false),
      dirty_(false),
      splitPacked_(false),
      shownSig_(0),
      shownSignal_(0) {
    buildUi();
    std::string error;
    if (!repo_.reload(&error)) {
        setStatus(error.empty() ? tr("画面载入失败") : utf8(error), "statusAlarm");
    }
    reloadViews();
}

void QuickEditWindow::buildUi() {
    setWindowTitle(tr("图形组态快速编辑"));
    QWidget* central = new QWidget(this);
    central->setObjectName("quickEdit");
    QVBoxLayout* root = new QVBoxLayout(central);
    tightenLayout(root, 4, 2);

    QMenu* fileMenu = menuBar()->addMenu(tr("文件"));
    QAction* saveAction = fileMenu->addAction(tr("保存写回"));
    QAction* reloadAction = fileMenu->addAction(tr("从库重载"));
    connect(saveAction, &QAction::triggered, this, &QuickEditWindow::onSave);
    connect(reloadAction, &QAction::triggered, this, &QuickEditWindow::onReload);
    QToolBar* toolBar = addToolBar(tr("文件"));
    toolBar->setObjectName("drawToolBar");
    toolBar->setMovable(false);
    toolBar->setFloatable(false);
    toolBar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    toolBar->setContentsMargins(2, 0, 2, 0);
    if (toolBar->layout()) {
        toolBar->layout()->setContentsMargins(2, 0, 2, 0);
        toolBar->layout()->setSpacing(4);
    }
    toolBar->addAction(saveAction);
    toolBar->addAction(reloadAction);

    pictureModel_ = new PictureModel(this);
    elementModel_ = new ElementModel(this);
    pictureView_ = new QTableView(central);
    elementView_ = new QTableView(central);
    pictureView_->setModel(pictureModel_);
    elementView_->setModel(elementModel_);
    QTableView* tables[2] = {pictureView_, elementView_};
    for (int i = 0; i < 2; ++i) {
        tables[i]->setSelectionBehavior(QAbstractItemView::SelectRows);
        tables[i]->setSelectionMode(QAbstractItemView::SingleSelection);
        tables[i]->setEditTriggers(QAbstractItemView::NoEditTriggers);
        tables[i]->setAlternatingRowColors(true);
        tables[i]->verticalHeader()->hide();
        tables[i]->setTextElideMode(Qt::ElideNone);
        tables[i]->setWordWrap(false);
        tables[i]->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        tables[i]->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        tables[i]->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        tables[i]->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        tables[i]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        tables[i]->setMinimumHeight(80);
        QHeaderView* header = tables[i]->horizontalHeader();
        header->setTextElideMode(Qt::ElideNone);
        header->setStretchLastSection(false);
        header->setSectionResizeMode(QHeaderView::Interactive);
        header->setMinimumSectionSize(24);
    }

    library_ = new QListWidget(central);
    library_->setObjectName("symbolLibrary");
    library_->setViewMode(QListView::ListMode);
    library_->setIconSize(QSize(40, 40));
    library_->setSpacing(2);
    library_->setTextElideMode(Qt::ElideNone);
    library_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    library_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    library_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    library_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    library_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    library_->setMinimumHeight(80);

    canvas_ = new DiagramCanvas(central);
    QLabel* canvasHint = new QLabel(tr("选中图元后改绑定和常用属性。拖动只改画面内容，保存才写回。"), central);
    canvasHint->setWordWrap(true);
    canvasHint->setContentsMargins(0, 0, 0, 0);
    canvasHint->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    picNameLabel_ = new QLabel(central);
    fileNameLabel_ = new QLabel(central);
    siteLabel_ = new QLabel(central);
    remarkEdit_ = new QLineEdit(central);
    typeEdit_ = new QLineEdit(central);
    versionEdit_ = new QLineEdit(central);
    remarkEdit_->setObjectName("pictureRemark");
    symbolCombo_ = new QComboBox(central);
    sigCombo_ = new QComboBox(central);
    pointCombo_ = new QComboBox(central);
    sigCombo_->addItem(tr("不绑定"), draw::SigNone);
    sigCombo_->addItem(tr("遥测"), draw::SigYc);
    sigCombo_->addItem(tr("遥信"), draw::SigYx);
    sigCombo_->addItem(tr("遥控"), draw::SigYk);
    sigCombo_->addItem(tr("遥调"), draw::SigYs);
    sigCombo_->setToolTip(tr("遥调写入已有点表 ARPSET（遥设）"));

    QGroupBox* pictureBox = new QGroupBox(tr("画面"), central);
    QFormLayout* pictureForm = new QFormLayout(pictureBox);
    pictureForm->setRowWrapPolicy(QFormLayout::DontWrapRows);
    tightenForm(pictureForm);
    pictureForm->addRow(tr("画面名"), picNameLabel_);
    pictureForm->addRow(tr("文件名"), fileNameLabel_);
    pictureForm->addRow(tr("站号"), siteLabel_);
    pictureForm->addRow(tr("备注"), remarkEdit_);
    pictureForm->addRow(tr("类型"), typeEdit_);
    pictureForm->addRow(tr("版本"), versionEdit_);

    QGroupBox* bindBox = new QGroupBox(tr("图元绑定"), central);
    QFormLayout* bindForm = new QFormLayout(bindBox);
    bindForm->setRowWrapPolicy(QFormLayout::DontWrapRows);
    tightenForm(bindForm);
    bindForm->addRow(tr("图元"), symbolCombo_);
    bindForm->addRow(tr("四遥"), sigCombo_);
    bindForm->addRow(tr("测点"), pointCombo_);

    QGroupBox* attrBox = new QGroupBox(tr("常用属性"), central);
    attrForm_ = new QFormLayout(attrBox);
    attrForm_->setRowWrapPolicy(QFormLayout::DontWrapRows);
    tightenForm(attrForm_);

    QWidget* formHost = new QWidget(central);
    QVBoxLayout* formLayout = new QVBoxLayout(formHost);
    tightenLayout(formLayout, 0, 4);
    formLayout->addWidget(pictureBox);
    formLayout->addWidget(bindBox);
    formLayout->addWidget(attrBox);
    formLayout->addStretch(1);
    formLayout->setSizeConstraint(QLayout::SetMinimumSize);
    QScrollArea* scroll = new QScrollArea(central);
    scroll->setObjectName("attrScroll");
    scroll->setWidgetResizable(true);
    scroll->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setWidget(formHost);
    scroll->setMinimumHeight(80);
    fitAttributeHost(scroll);

    logView_ = new QPlainTextEdit(central);
    logView_->setObjectName("writeLog");
    logView_->setReadOnly(true);
    logView_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    QWidget* picturePane = new QWidget(central);
    QVBoxLayout* pictureLayout = new QVBoxLayout(picturePane);
    tightenLayout(pictureLayout, 2, 2);
    pictureLayout->addWidget(new QLabel(tr("画面"), picturePane));
    pictureLayout->addWidget(pictureView_, 1);

    QWidget* libraryPane = new QWidget(central);
    QVBoxLayout* libraryLayout = new QVBoxLayout(libraryPane);
    tightenLayout(libraryLayout, 2, 2);
    libraryLayout->addWidget(new QLabel(tr("图元库"), libraryPane));
    libraryLayout->addWidget(library_, 1);

    QWidget* canvasPane = new QWidget(central);
    QVBoxLayout* canvasLayout = new QVBoxLayout(canvasPane);
    tightenLayout(canvasLayout, 2, 2);
    canvasLayout->addWidget(new QLabel(tr("接线"), canvasPane));
    canvasLayout->addWidget(canvasHint);
    canvas_->setMinimumSize(canvas_->sizeHint());
    QScrollArea* canvasScroll = new QScrollArea(canvasPane);
    canvasScroll->setObjectName("canvasScroll");
    canvasScroll->setFrameShape(QFrame::NoFrame);
    // 大视口仍铺满画布；minimumSize 等于 sizeHint，视口更小时不会把画布压得更小。
    canvasScroll->setWidgetResizable(true);
    canvasScroll->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    canvasScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    canvasScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    canvasScroll->setWidget(canvas_);
    canvas_->setAutoFillBackground(false);
    canvasScroll->viewport()->setAutoFillBackground(false);
    canvasScroll->setMinimumHeight(80);
    canvasScroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    canvasLayout->addWidget(canvasScroll, 1);

    QWidget* elementPane = new QWidget(central);
    QVBoxLayout* elementLayout = new QVBoxLayout(elementPane);
    tightenLayout(elementLayout, 2, 2);
    elementLayout->addWidget(new QLabel(tr("画面图元"), elementPane));
    elementLayout->addWidget(elementView_, 1);

    QWidget* editorPane = new QWidget(central);
    QVBoxLayout* editorLayout = new QVBoxLayout(editorPane);
    tightenLayout(editorLayout, 2, 2);
    editorLayout->addWidget(scroll, 1);

    QWidget* logPane = new QWidget(central);
    QVBoxLayout* logLayout = new QVBoxLayout(logPane);
    tightenLayout(logLayout, 2, 2);
    logLayout->addWidget(new QLabel(tr("写回记录"), logPane));
    logLayout->addWidget(logView_, 1);

    QSplitter* left = new QSplitter(Qt::Vertical, central);
    left->addWidget(picturePane);
    left->addWidget(libraryPane);
    left->setStretchFactor(0, 1);
    left->setStretchFactor(1, 2);
    left->setChildrenCollapsible(false);
    left->setHandleWidth(6);
    left->setContentsMargins(0, 0, 0, 0);

    QSplitter* center = new QSplitter(Qt::Vertical, central);
    center->addWidget(canvasPane);
    center->addWidget(elementPane);
    center->setStretchFactor(0, 3);
    center->setStretchFactor(1, 2);
    center->setChildrenCollapsible(false);
    center->setHandleWidth(6);
    center->setContentsMargins(0, 0, 0, 0);

    QSplitter* right = new QSplitter(Qt::Vertical, central);
    right->addWidget(editorPane);
    right->addWidget(logPane);
    right->setStretchFactor(0, 3);
    right->setStretchFactor(1, 1);
    right->setChildrenCollapsible(false);
    right->setHandleWidth(6);
    right->setContentsMargins(0, 0, 0, 0);

    QSplitter* outer = new QSplitter(Qt::Horizontal, central);
    outer->setObjectName("drawSplit");
    outer->addWidget(left);
    outer->addWidget(center);
    outer->addWidget(right);
    outer->setStretchFactor(0, 2);
    outer->setStretchFactor(1, 3);
    outer->setStretchFactor(2, 2);
    outer->setChildrenCollapsible(false);
    outer->setHandleWidth(6);
    outer->setContentsMargins(0, 0, 0, 0);
    left->setMinimumWidth(160);
    center->setMinimumWidth(200);
    right->setMinimumWidth(180);

    ContentScrollArea* pageScroll = new ContentScrollArea(central);
    pageScroll->setObjectName("pageScroll");
    pageScroll->setFrameShape(QFrame::NoFrame);
    // 外层按子栏 minimumWidth 之和垫高分割条。视口更窄时出滚动条，不把子控件压到最小尺寸以下。
    pageScroll->setWidgetResizable(true);
    pageScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    pageScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    pageScroll->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    pageScroll->setWidget(outer);
    raiseSplitMinimum(outer);
    outer->setAutoFillBackground(false);
    pageScroll->viewport()->setAutoFillBackground(false);

    statusLabel_ = new QLabel(central);
    statusLabel_->setWordWrap(true);
    root->addWidget(pageScroll, 1);
    root->addWidget(statusLabel_);
    setCentralWidget(central);

    connect(pictureView_->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, &QuickEditWindow::onPictureChanged);
    connect(elementView_->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, &QuickEditWindow::onElementChanged);
    connect(symbolCombo_, SIGNAL(currentIndexChanged(int)), this, SLOT(onSymbolChanged(int)));
    connect(sigCombo_, SIGNAL(currentIndexChanged(int)), this, SLOT(onSigTypeChanged(int)));
    connect(pointCombo_, SIGNAL(currentIndexChanged(int)), this, SLOT(onPointChanged(int)));
    connect(library_, &QListWidget::itemClicked, this, &QuickEditWindow::onLibraryActivated);
    connect(canvas_, &DiagramCanvas::elementActivated, this, &QuickEditWindow::onCanvasActivated);
    connect(canvas_, &DiagramCanvas::elementMoved, this, &QuickEditWindow::onCanvasMoved);
    connect(remarkEdit_, &QLineEdit::textChanged, this, &QuickEditWindow::onMetaEdited);
    connect(typeEdit_, &QLineEdit::textChanged, this, &QuickEditWindow::onMetaEdited);
    connect(versionEdit_, &QLineEdit::textChanged, this, &QuickEditWindow::onMetaEdited);
    setStatus(tr("内存库可替换为 arp_db::Session::exec。保存后走 DBMODIFYVERSION。"), "statusMaintain");
}

void QuickEditWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    QTimer::singleShot(0, this, [this]() {
        if (splitPacked_) {
            return;
        }
        QSplitter* outer = findChild<QSplitter*>("drawSplit");
        if (!outer || outer->width() < 200) {
            return;
        }
        splitPacked_ = true;
        packSplitters();
    });
}

void QuickEditWindow::packSplitters() {
    QSplitter* outer = findChild<QSplitter*>("drawSplit");
    if (!outer || outer->count() != 3) {
        return;
    }
    const int handles = outer->handleWidth() * (outer->count() - 1);
    const int total = outer->width() - handles;
    if (total < 240) {
        return;
    }
    const int canvasFloor = 560;
    const int rightFloor = 240;
    const int pictureNeed = pictureColumnWidth(pictureView_);
    int leftW = 0;
    int centerW = 0;
    int rightW = 0;
    if (pictureNeed > 0 && pictureNeed + canvasFloor + rightFloor <= total) {
        leftW = pictureNeed;
        rightW = rightFloor;
        centerW = total - leftW - rightW;
    } else {
        centerW = total * 48 / 100;
        if (centerW < canvasFloor && total > canvasFloor + 320) {
            centerW = canvasFloor;
        }
        const int rest = total - centerW;
        leftW = rest * 56 / 100;
        rightW = rest - leftW;
    }
    if (leftW < 140) {
        leftW = 140;
    }
    if (rightW < 160) {
        rightW = 160;
    }
    if (leftW + rightW >= total - 160) {
        centerW = total * 48 / 100;
        const int rest = total - centerW;
        leftW = rest / 2;
        rightW = rest - leftW;
    } else {
        centerW = total - leftW - rightW;
    }
    QList<int> widths;
    widths << leftW << centerW << rightW;
    outer->setSizes(widths);
    packVertical(qobject_cast<QSplitter*>(outer->widget(0)), 34);
    packVertical(qobject_cast<QSplitter*>(outer->widget(1)), 68);
    packVertical(qobject_cast<QSplitter*>(outer->widget(2)), 74);
}

void QuickEditWindow::setStatus(const QString& text, const QString& role) {
    statusLabel_->setObjectName(role);
    statusLabel_->setText(text);
    statusLabel_->style()->unpolish(statusLabel_);
    statusLabel_->style()->polish(statusLabel_);
}

void QuickEditWindow::appendTrace(const std::vector<draw::ExecTrace>& trace) {
    for (size_t i = 0; i < trace.size(); ++i) {
        logView_->appendPlainText(brief_sql(trace[i].statement));
        logView_->appendPlainText(tr("结果 ") + QString::number(trace[i].code) + tr("，行 ") +
                                   QString::number(trace[i].affected) +
                                   (trace[i].message.empty() ? QString() : QString(" ") + utf8(trace[i].message)));
    }
}

void QuickEditWindow::rebuildLibrary() {
    QSignalBlocker blockCombo(symbolCombo_);
    library_->clear();
    symbolCombo_->clear();
    const std::vector<draw::SymbolRow>& symbols = repo_.symbols();
    for (size_t i = 0; i < symbols.size(); ++i) {
        const QString graName = utf8(symbols[i].graName);
        QString hint;
        if (symbols[i].graId == draw::kGraRemoteControl) {
            hint = tr("仅形状与绑定，不执行");
        }
        QPixmap pixmap(48, 48);
        pixmap.fill(Qt::white);
        QPainter painter(&pixmap);
        if (!draw::SymbolPainter::paintCatalog(&painter, QRectF(4, 4, 40, 40), symbols[i].graId, graName, hint)) {
            draw::SymbolPainter::paint(&painter, QRectF(4, 4, 40, 40), symbols[i].graType);
        }
        painter.end();
        QListWidgetItem* item = new QListWidgetItem(QIcon(pixmap), graName, library_);
        item->setData(Qt::UserRole, symbols[i].graId);
        QString group = tr("一次设备");
        if (symbols[i].grpId == 2) {
            group = tr("新能源");
        } else if (symbols[i].grpId == draw::kGrpRunStatus) {
            group = tr("运行状态");
        } else if (symbols[i].grpId == draw::kGrpFourRemote) {
            group = tr("四遥显示");
        }
        QString tip = group + QString("  ") + utf8(symbols[i].remark);
        if (!hint.isEmpty() && !tip.contains(hint)) {
            tip += QString("  ") + hint;
        }
        item->setToolTip(tip);
        symbolCombo_->addItem(graName, symbols[i].graId);
        if (!hint.isEmpty()) {
            symbolCombo_->setItemData(symbolCombo_->count() - 1, tip, Qt::ToolTipRole);
        }
    }
    widenSymbolLibrary(library_);
    raiseSplitMinimum(findChild<QSplitter*>("drawSplit"));
}

void QuickEditWindow::reloadViews() {
    int keepId = havePicture_ ? editing_.picId : -1;
    reloading_ = true;
    pictureModel_->resetRows(repo_.pictures());
    rebuildLibrary();
    int row = 0;
    const std::vector<draw::PictureRow>& pictures = repo_.pictures();
    for (size_t i = 0; i < pictures.size(); ++i) {
        if (pictures[i].picId == keepId) {
            row = static_cast<int>(i);
            break;
        }
    }
    if (!pictures.empty()) {
        pictureView_->selectRow(row);
    }
    reloading_ = false;
    if (pictures.empty()) {
        havePicture_ = false;
        fitTableColumns(pictureView_);
        fitTableColumns(elementView_);
        setStatus(tr("没有画面数据"), "statusMaintain");
        return;
    }
    showPicture(row);
    fitTableColumns(pictureView_);
    fitTableColumns(elementView_);
}

void QuickEditWindow::showPicture(int row) {
    const std::vector<draw::PictureRow>& pictures = repo_.pictures();
    if (row < 0 || row >= static_cast<int>(pictures.size())) {
        havePicture_ = false;
        return;
    }
    filling_ = true;
    pictureRow_ = row;
    editing_ = pictures[row];
    havePicture_ = true;
    pending_.clear();
    shownSig_ = 0;
    shownSignal_ = 0;
    picNameLabel_->setText(utf8(editing_.picName));
    fileNameLabel_->setText(utf8(editing_.picFileName));
    siteLabel_->setText(QString::number(editing_.siteId));
    remarkEdit_->setText(utf8(editing_.remark));
    typeEdit_->setText(QString::number(editing_.scenePicType));
    versionEdit_->setText(utf8(editing_.picVersion));
    std::vector<ElementDisplay> displays;
    for (size_t i = 0; i < editing_.elements.size(); ++i) {
        displays.push_back(make_display(editing_.elements[i], repo_));
    }
    elementModel_->resetRows(displays);
    canvas_->setItems(editing_.elements, repo_.symbols());
    if (!editing_.elements.empty()) {
        elementView_->selectRow(0);
        showElement(0);
    } else {
        elementRow_ = -1;
        clearElementForm();
    }
    filling_ = false;
    dirty_ = false;
    fitTableColumns(pictureView_);
    fitTableColumns(elementView_);
}

void QuickEditWindow::clearElementForm() {
    QSignalBlocker blockSymbol(symbolCombo_);
    QSignalBlocker blockSig(sigCombo_);
    QSignalBlocker blockPoint(pointCombo_);
    symbolCombo_->setCurrentIndex(-1);
    sigCombo_->setCurrentIndex(0);
    pointCombo_->clear();
    shownSig_ = 0;
    shownSignal_ = 0;
    refillAttributes();
}

void QuickEditWindow::refillPoints(int sigType, int signalId) {
    QSignalBlocker blocker(pointCombo_);
    pointCombo_->clear();
    if (sigType == draw::SigNone) {
        pointCombo_->setEnabled(false);
        return;
    }
    pointCombo_->setEnabled(true);
    int select = -1;
    const std::vector<draw::PointRow>& points = repo_.points();
    for (size_t i = 0; i < points.size(); ++i) {
        if (points[i].sigType != sigType) {
            continue;
        }
        QString label = QString::number(points[i].pointId) + "  " + utf8(points[i].name);
        pointCombo_->addItem(label, points[i].signalId);
        if (points[i].signalId == signalId) {
            select = pointCombo_->count() - 1;
        }
    }
    if (select >= 0) {
        pointCombo_->setCurrentIndex(select);
    } else if (pointCombo_->count() > 0) {
        pointCombo_->setCurrentIndex(0);
    }
}

void QuickEditWindow::refillAttributes() {
    while (attrForm_->count() > 0) {
        QLayoutItem* child = attrForm_->takeAt(0);
        if (!child) {
            break;
        }
        if (QWidget* widget = child->widget()) {
            delete widget;
        }
        delete child;
    }
    const draw::AttrDef* attrs = draw::attributes_for(shownSig_);
    if (attrs && shownSignal_ > 0) {
        const draw::PointRow* point = repo_.point(shownSig_, shownSignal_);
        std::map<std::string, std::string> values;
        if (point) {
            values = point->fields;
        }
        for (size_t i = 0; i < pending_.size(); ++i) {
            if (pending_[i].sigType == shownSig_ && pending_[i].signalId == shownSignal_) {
                for (size_t f = 0; f < pending_[i].fields.size(); ++f) {
                    values[pending_[i].fields[f].column] = pending_[i].fields[f].value;
                }
            }
        }
        for (int i = 0; attrs[i].column; ++i) {
            QLineEdit* edit = new QLineEdit(attrForm_->parentWidget());
            edit->setObjectName(QString("attr_") + attrs[i].column);
            std::map<std::string, std::string>::const_iterator found = values.find(attrs[i].column);
            if (found != values.end()) {
                edit->setText(utf8(found->second));
            }
            connect(edit, &QLineEdit::textChanged, this, &QuickEditWindow::onMetaEdited);
            attrForm_->addRow(attributeCaption(attrs[i].column), edit);
        }
    }
    fitAttributeHost(findChild<QScrollArea*>("attrScroll"));
}

void QuickEditWindow::stashAttributes() {
    if (shownSig_ <= 0 || shownSignal_ <= 0) {
        return;
    }
    const draw::AttrDef* attrs = draw::attributes_for(shownSig_);
    if (!attrs) {
        return;
    }
    draw::PointUpdate update;
    update.sigType = shownSig_;
    update.signalId = shownSignal_;
    for (int i = 0; attrs[i].column; ++i) {
        QLineEdit* edit = findChild<QLineEdit*>(QString("attr_") + attrs[i].column);
        if (!edit) {
            continue;
        }
        draw::FieldValue field;
        field.column = attrs[i].column;
        field.value = edit->text().trimmed().toStdString();
        field.text = attrs[i].isText != 0;
        update.fields.push_back(field);
    }
    bool replaced = false;
    for (size_t i = 0; i < pending_.size(); ++i) {
        if (pending_[i].sigType == update.sigType && pending_[i].signalId == update.signalId) {
            pending_[i] = update;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        pending_.push_back(update);
    }
}

void QuickEditWindow::stashElement() {
    if (elementRow_ < 0 || elementRow_ >= static_cast<int>(editing_.elements.size())) {
        return;
    }
    draw::ElementBind& element = editing_.elements[elementRow_];
    if (symbolCombo_->currentIndex() >= 0) {
        element.graId = symbolCombo_->currentData().toInt();
    }
    element.sigType = sigCombo_->currentData().toInt();
    if (element.sigType == draw::SigNone) {
        element.signalId = 0;
    } else {
        element.signalId = pointCombo_->currentData().toInt();
    }
    stashAttributes();
}

void QuickEditWindow::refreshElementRow() {
    if (elementRow_ < 0 || elementRow_ >= static_cast<int>(editing_.elements.size())) {
        return;
    }
    elementModel_->setDisplay(elementRow_, make_display(editing_.elements[elementRow_], repo_));
}

void QuickEditWindow::refreshCanvas() {
    int selected = canvas_->selectedElemId();
    canvas_->setItems(editing_.elements, repo_.symbols());
    canvas_->setSelectedElemId(selected);
}

void QuickEditWindow::showElement(int row) {
    if (row < 0 || row >= static_cast<int>(editing_.elements.size())) {
        elementRow_ = -1;
        clearElementForm();
        return;
    }
    filling_ = true;
    elementRow_ = row;
    const draw::ElementBind& element = editing_.elements[row];
    int symbolIndex = symbolCombo_->findData(element.graId);
    symbolCombo_->setCurrentIndex(symbolIndex);
    int sigIndex = sigCombo_->findData(element.sigType);
    sigCombo_->setCurrentIndex(sigIndex < 0 ? 0 : sigIndex);
    refillPoints(element.sigType, element.signalId);
    shownSig_ = element.sigType;
    shownSignal_ = element.sigType == draw::SigNone ? 0 : pointCombo_->currentData().toInt();
    refillAttributes();
    canvas_->setSelectedElemId(element.elemId);
    filling_ = false;
}

void QuickEditWindow::onPictureChanged(const QModelIndex& current, const QModelIndex&) {
    if (reloading_ || filling_ || !current.isValid()) {
        return;
    }
    if (current.row() == pictureRow_) {
        return;
    }
    if (dirty_) {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(tr("未写回"));
        box.setText(tr("当前画面的修改还没有写回，要放弃吗？"));
        QPushButton* abandon = box.addButton(tr("放弃"), QMessageBox::AcceptRole);
        box.addButton(tr("返回"), QMessageBox::RejectRole);
        box.exec();
        if (box.clickedButton() != abandon) {
            reloading_ = true;
            pictureView_->selectRow(pictureRow_);
            reloading_ = false;
            return;
        }
    }
    showPicture(current.row());
}

void QuickEditWindow::onElementChanged(const QModelIndex& current, const QModelIndex&) {
    if (reloading_ || filling_ || !current.isValid()) {
        return;
    }
    if (current.row() == elementRow_) {
        return;
    }
    stashElement();
    showElement(current.row());
}

void QuickEditWindow::onSymbolChanged(int) {
    if (filling_ || reloading_ || elementRow_ < 0) {
        return;
    }
    editing_.elements[elementRow_].graId = symbolCombo_->currentData().toInt();
    dirty_ = true;
    refreshElementRow();
    refreshCanvas();
}

void QuickEditWindow::onSigTypeChanged(int) {
    if (filling_ || reloading_ || elementRow_ < 0) {
        return;
    }
    stashAttributes();
    int sigType = sigCombo_->currentData().toInt();
    editing_.elements[elementRow_].sigType = sigType;
    filling_ = true;
    refillPoints(sigType, 0);
    int signalId = sigType == draw::SigNone ? 0 : pointCombo_->currentData().toInt();
    editing_.elements[elementRow_].signalId = signalId;
    shownSig_ = sigType;
    shownSignal_ = signalId;
    refillAttributes();
    filling_ = false;
    dirty_ = true;
    refreshElementRow();
}

void QuickEditWindow::onPointChanged(int) {
    if (filling_ || reloading_ || elementRow_ < 0) {
        return;
    }
    stashAttributes();
    int signalId = pointCombo_->currentData().toInt();
    editing_.elements[elementRow_].signalId = signalId;
    shownSig_ = sigCombo_->currentData().toInt();
    shownSignal_ = signalId;
    refillAttributes();
    dirty_ = true;
    refreshElementRow();
}

void QuickEditWindow::onLibraryActivated(QListWidgetItem* item) {
    if (filling_ || !item || elementRow_ < 0) {
        return;
    }
    int graId = item->data(Qt::UserRole).toInt();
    editing_.elements[elementRow_].graId = graId;
    QSignalBlocker blocker(symbolCombo_);
    symbolCombo_->setCurrentIndex(symbolCombo_->findData(graId));
    dirty_ = true;
    refreshElementRow();
    refreshCanvas();
}

void QuickEditWindow::onCanvasActivated(int elemId) {
    for (int row = 0; row < elementModel_->rowCount(); ++row) {
        if (elementModel_->elemId(row) == elemId) {
            if (row != elementRow_) {
                elementView_->selectRow(row);
            }
            return;
        }
    }
}

void QuickEditWindow::onCanvasMoved(int elemId, int x, int y) {
    for (size_t i = 0; i < editing_.elements.size(); ++i) {
        if (editing_.elements[i].elemId == elemId) {
            editing_.elements[i].x = x;
            editing_.elements[i].y = y;
            dirty_ = true;
            return;
        }
    }
}

void QuickEditWindow::onMetaEdited() {
    if (!filling_) {
        dirty_ = true;
    }
}

bool QuickEditWindow::collect(draw::SaveRequest* request, QString* error) {
    if (!havePicture_) {
        if (error) {
            *error = tr("没有选中画面");
        }
        return false;
    }
    stashElement();
    bool typeOk = false;
    int picType = typeEdit_->text().trimmed().toInt(&typeOk);
    if (!typeOk) {
        if (error) {
            *error = tr("画面类型需要数字");
        }
        return false;
    }
    request->picId = editing_.picId;
    request->remark = remarkEdit_->text().trimmed().toStdString();
    request->scenePicType = picType;
    request->picVersion = versionEdit_->text().trimmed().toStdString();
    request->elements = editing_.elements;
    request->points = pending_;
    return true;
}

void QuickEditWindow::onSave() {
    draw::SaveRequest request;
    QString error;
    if (!collect(&request, &error)) {
        setStatus(error, "statusAlarm");
        return;
    }
    draw::SaveResult result;
    if (!repo_.save(request, &result) || !result.ok) {
        appendTrace(result.trace);
        setStatus(result.error.empty() ? tr("写回失败") : utf8(result.error), "statusAlarm");
        return;
    }
    appendTrace(result.trace);
    if (!result.changed) {
        setStatus(tr("没有改动，未写版本通道"), "statusMaintain");
        return;
    }
    dirty_ = false;
    reloadViews();
    setStatus(tr("已写回。版本通道 修改标志=") + QString::number(result.version.modifyFlag) +
                  tr(" 库版本=") + utf8(result.version.dbVersion) + tr(" 修改结果=") +
                  QString::number(result.version.modifyResult),
              "statusNormal");
}

void QuickEditWindow::onReload() {
    if (dirty_) {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(tr("未写回"));
        box.setText(tr("当前修改还没有写回，要放弃并重载吗？"));
        QPushButton* abandon = box.addButton(tr("放弃"), QMessageBox::AcceptRole);
        box.addButton(tr("返回"), QMessageBox::RejectRole);
        box.exec();
        if (box.clickedButton() != abandon) {
            return;
        }
    }
    std::string error;
    if (!repo_.reload(&error)) {
        setStatus(error.empty() ? tr("重载失败") : utf8(error), "statusAlarm");
        return;
    }
    dirty_ = false;
    reloadViews();
    setStatus(tr("已从库重载"), "statusNormal");
}

bool QuickEditWindow::smoke(QString* error) {
    if (pictureModel_->rowCount() < 1) {
        if (error) {
            *error = QuickEditWindow::tr("没有样例画面");
        }
        return false;
    }
    showPicture(0);
    const int catalogIds[] = {draw::kGraRemoteLocal, draw::kGraNetStatus, draw::kGraAnalogDisplay,
                              draw::kGraRemoteControl, draw::kGraSetpoint};
    const char* catalogNames[] = {"远方就地", "网络状态", "遥测显示", "遥控", "遥调"};
    for (int i = 0; i < 5; ++i) {
        bool listed = false;
        for (int row = 0; row < library_->count(); ++row) {
            QListWidgetItem* item = library_->item(row);
            if (item && item->text() == utf8(catalogNames[i]) && item->data(Qt::UserRole).toInt() == catalogIds[i]) {
                listed = true;
                break;
            }
        }
        if (!listed || symbolCombo_->findData(catalogIds[i]) < 0) {
            if (error) {
                *error = tr("图元列表缺少") + utf8(catalogNames[i]);
            }
            return false;
        }
    }
    int ycRow = -1;
    for (int row = 0; row < elementModel_->rowCount(); ++row) {
        if (elementModel_->signalId(row) == 101) {
            ycRow = row;
        }
    }
    if (ycRow < 0) {
        if (error) {
            *error = QuickEditWindow::tr("样例画面没有遥测图元");
        }
        return false;
    }
    elementView_->selectRow(ycRow);
    remarkEdit_->setText(utf8("样例画面-已改"));
    if (pictureModel_->headerData(0, Qt::Horizontal, Qt::DisplayRole).toString() != tr("画面号") ||
        elementModel_->headerData(4, Qt::Horizontal, Qt::DisplayRole).toString() != tr("点号") ||
        captionLooksLikeColumn(pictureModel_->headerData(1, Qt::Horizontal, Qt::DisplayRole).toString())) {
        if (error) {
            *error = tr("表头不是中文");
        }
        return false;
    }
    QLineEdit* scale = findChild<QLineEdit*>("attr_SCALE");
    QLabel* scaleLabel = scale ? qobject_cast<QLabel*>(attrForm_->labelForField(scale)) : 0;
    if (!scaleLabel || scaleLabel->text() != tr("系数") || captionLooksLikeColumn(scaleLabel->text())) {
        if (error) {
            *error = tr("系数标签不是中文");
        }
        return false;
    }
    for (int row = 0; row < attrForm_->rowCount(); ++row) {
        QLayoutItem* item = attrForm_->itemAt(row, QFormLayout::LabelRole);
        QLabel* label = item ? qobject_cast<QLabel*>(item->widget()) : 0;
        if (!label || captionLooksLikeColumn(label->text())) {
            if (error) {
                *error = tr("属性标签不是中文");
            }
            return false;
        }
    }
    scale->setText("2.5");
    onSave();
    if (!statusLabel_->text().contains(utf8("修改标志=1")) || !statusLabel_->text().contains(utf8("修改结果=0"))) {
        if (error) {
            *error = statusLabel_->text();
        }
        return false;
    }
    const draw::PointRow* point = repo_.point(draw::SigYc, 101);
    const draw::PictureRow* picture = repo_.picture(1);
    if (!point || point->fields.at("SCALE") != "2.5" || !picture || picture->remark != "样例画面-已改") {
        if (error) {
            *error = QuickEditWindow::tr("界面写回没有进点表或画面");
        }
        return false;
    }
    elementView_->selectRow(ycRow);
    scale = findChild<QLineEdit*>("attr_SCALE");
    if (!scale || scale->text() != "2.5" || remarkEdit_->text() != utf8("样例画面-已改")) {
        if (error) {
            *error = QuickEditWindow::tr("写回后界面没有重读");
        }
        return false;
    }
    onSave();
    if (!statusLabel_->text().contains(utf8("没有改动"))) {
        if (error) {
            *error = statusLabel_->text();
        }
        return false;
    }
    resize(1440, 900);
    show();
    QApplication::processEvents();
    for (int row = 0; row < pictureModel_->rowCount() && row < 2; ++row) {
        showPicture(row);
        QApplication::processEvents();
        const QImage windowShot = grab().toImage();
        const QImage canvasShot = canvas_->grab().toImage();
        windowShot.save(QString("/tmp/arp-draw-window-%1.png").arg(row + 1));
        canvasShot.save(QString("/tmp/arp-draw-canvas-%1.png").arg(row + 1));
    }
    resize(640, 420);
    show();
    QApplication::processEvents();
    QSplitter* split = findChild<QSplitter*>("drawSplit");
    QScrollArea* pageScroll = findChild<QScrollArea*>("pageScroll");
    QScrollArea* canvasScroll = findChild<QScrollArea*>("canvasScroll");
    if (!split || split->count() != 3 || split->handleWidth() < 4 || !split->handle(1) || !split->handle(1)->isVisible() ||
        !pageScroll || !canvasScroll || canvas_->minimumWidth() < 520 || canvas_->minimumHeight() < 420) {
        if (error) {
            *error = tr("缩小后布局不可滚动");
        }
        return false;
    }
    QTableView* headerViews[2] = {pictureView_, elementView_};
    for (int viewIndex = 0; viewIndex < 2; ++viewIndex) {
        QTableView* view = headerViews[viewIndex];
        QFontMetrics metrics(view->horizontalHeader()->font());
        for (int column = 0; column < view->model()->columnCount(); ++column) {
            const QString title = view->model()->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
            const int need = metrics.horizontalAdvance(title) + 16;
            if (view->horizontalHeader()->sectionSize(column) < need) {
                if (error) {
                    *error = tr("表头被裁切 ") + title;
                }
                return false;
            }
        }
    }
    QToolBar* toolBar = findChild<QToolBar*>("drawToolBar");
    if (!toolBar || !toolBar->isVisible()) {
        if (error) {
            *error = tr("工具栏不可见");
        }
        return false;
    }
    bool toolSave = false;
    bool toolReload = false;
    const QList<QAction*> toolActions = toolBar->actions();
    for (int i = 0; i < toolActions.size(); ++i) {
        QAction* action = toolActions.at(i);
        if (!action) {
            continue;
        }
        if (action->text() == tr("保存写回")) {
            toolSave = true;
        }
        if (action->text() == tr("从库重载")) {
            toolReload = true;
        }
    }
    if (!toolSave || !toolReload) {
        if (error) {
            *error = tr("工具栏动作不全");
        }
        return false;
    }
    int remarkColumn = -1;
    for (int column = 0; column < pictureModel_->columnCount(); ++column) {
        if (pictureModel_->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString() == tr("备注")) {
            remarkColumn = column;
        }
    }
    if (remarkColumn < 0) {
        if (error) {
            *error = tr("表头不是中文");
        }
        return false;
    }
    int remarkTextWidth = 0;
    const QFontMetrics remarkMetrics(pictureView_->font());
    for (int row = 0; row < pictureModel_->rowCount(); ++row) {
        const QString remarkText =
            pictureModel_->data(pictureModel_->index(row, remarkColumn), Qt::DisplayRole).toString();
        const int remarkWidth = remarkMetrics.horizontalAdvance(remarkText);
        if (remarkWidth > remarkTextWidth) {
            remarkTextWidth = remarkWidth;
        }
    }
    if (pictureView_->columnWidth(remarkColumn) < remarkTextWidth) {
        if (error) {
            *error = tr("备注列被裁切");
        }
        return false;
    }
    int pictureColumns = 0;
    for (int column = 0; column < pictureModel_->columnCount(); ++column) {
        pictureColumns += pictureView_->columnWidth(column);
    }
    if (pictureView_->viewport()->width() < pictureColumns &&
        pictureView_->horizontalScrollBar()->maximum() <= 0) {
        if (error) {
            *error = tr("画面表不能横向滚动");
        }
        return false;
    }
    QScrollArea* attrScroll = findChild<QScrollArea*>("attrScroll");
    const QString attrNames[] = {tr("类型"), tr("版本"), tr("图元绑定"), tr("常用属性")};
    if (!attrScroll) {
        if (error) {
            *error = tr("属性区不能滚动");
        }
        return false;
    }
    for (int i = 0; i < 4; ++i) {
        if (!attributeLabelOk(attrScroll->widget(), attrScroll, attrNames[i])) {
            if (error) {
                *error = tr("属性标签被裁切 ") + attrNames[i];
            }
            return false;
        }
    }
    int libraryContent = 0;
    for (int row = 0; row < library_->count(); ++row) {
        libraryContent += library_->sizeHintForRow(row);
    }
    if (library_->viewport()->height() < libraryContent && library_->verticalScrollBar()->maximum() <= 0) {
        if (error) {
            *error = tr("图元列表不能滚动");
        }
        return false;
    }
    if (canvasScroll->viewport()->height() < canvas_->minimumHeight() &&
        canvasScroll->verticalScrollBar()->maximum() <= 0 && pageScroll->verticalScrollBar()->maximum() <= 0) {
        if (error) {
            *error = tr("画布缩小时被裁切");
        }
        return false;
    }
    grab().save("/tmp/arp-draw-small.png");
    int sampleRow = -1;
    for (int row = 0; row < pictureModel_->rowCount(); ++row) {
        if (pictureModel_->data(pictureModel_->index(row, 1), Qt::DisplayRole).toString() == utf8("样例画面")) {
            sampleRow = row;
            break;
        }
    }
    if (sampleRow < 0) {
        if (error) {
            *error = tr("没有样例画面");
        }
        return false;
    }
    showPicture(sampleRow);
    if (editing_.elements.empty()) {
        if (error) {
            *error = tr("样例画面没有图元");
        }
        return false;
    }
    elementView_->selectRow(0);
    showElement(0);
    if (elementRow_ < 0) {
        if (error) {
            *error = tr("样例画面没有图元");
        }
        return false;
    }
    const int placeIds[] = {draw::kGraRemoteLocal, draw::kGraNetStatus, draw::kGraAnalogDisplay,
                            draw::kGraRemoteControl, draw::kGraSetpoint};
    const char* placeNames[] = {"远方就地", "网络状态", "遥测显示", "遥控", "遥调"};
    QListWidgetItem* placeItems[5];
    for (int i = 0; i < 5; ++i) {
        placeItems[i] = 0;
    }
    for (int row = 0; row < library_->count(); ++row) {
        QListWidgetItem* item = library_->item(row);
        if (!item) {
            continue;
        }
        const int id = item->data(Qt::UserRole).toInt();
        for (int i = 0; i < 5; ++i) {
            if (id == placeIds[i]) {
                placeItems[i] = item;
            }
        }
    }
    for (int i = 0; i < 5; ++i) {
        if (!placeItems[i]) {
            if (error) {
                *error = tr("图元列表缺少") + utf8(placeNames[i]);
            }
            return false;
        }
    }
    if (canvas_->width() < 64 || canvas_->height() < 64) {
        canvas_->resize(canvas_->sizeHint());
        QApplication::processEvents();
    }
    if (elementRow_ < 0 || elementRow_ >= static_cast<int>(editing_.elements.size())) {
        if (error) {
            *error = tr("样例画面没有图元");
        }
        return false;
    }
    const int placedRow = elementRow_;
    const int placedId = editing_.elements[placedRow].elemId;
    const int placedCount = static_cast<int>(editing_.elements.size());
    const int placedSig = editing_.elements[placedRow].sigType;
    const int placedSignal = editing_.elements[placedRow].signalId;
    for (int i = 0; i < 5; ++i) {
        onLibraryActivated(placeItems[i]);
        const QModelIndex nameIndex = elementModel_->index(placedRow, 1);
        if (elementRow_ != placedRow || editing_.elements[placedRow].elemId != placedId ||
            static_cast<int>(editing_.elements.size()) != placedCount ||
            editing_.elements[placedRow].sigType != placedSig ||
            editing_.elements[placedRow].signalId != placedSignal) {
            if (error) {
                *error = tr("放置改动了当前图元以外的内容");
            }
            return false;
        }
        if (editing_.elements[placedRow].graId != placeIds[i] ||
            elementModel_->data(nameIndex, Qt::DisplayRole).toString() != utf8(placeNames[i])) {
            if (error) {
                *error = tr("没有放到画面图元 ") + utf8(placeNames[i]);
            }
            return false;
        }
        if (placeIds[i] == draw::kGraRemoteControl &&
            !placeItems[i]->toolTip().contains(tr("仅形状与绑定，不执行"))) {
            if (error) {
                *error = tr("遥控没有权限提示");
            }
            return false;
        }
        const QImage placed = canvas_->renderItem(placedId);
        int dark = 0;
        for (int y = 0; y < placed.height(); ++y) {
            for (int x = 0; x < placed.width(); ++x) {
                if (qGray(placed.pixel(x, y)) < 180) {
                    ++dark;
                }
            }
        }
        if (placed.isNull() || dark < 20) {
            if (error) {
                *error = tr("放置不可见 ") + utf8(placeNames[i]);
            }
            return false;
        }
    }
    const int deviceIds[] = {draw::GraEarthingSwitch, draw::GraTransformer2, draw::GraTransformer3,
                             draw::GraCurrentTransformer, draw::GraVoltageTransformer, draw::GraArrester,
                             draw::GraCapacitor, draw::kGraDcPanel, draw::kGraFeeder, draw::kGraBayDoor,
                             draw::kGraGroundWire, draw::kGraStationTransformer, draw::kGraGroundingTransformer,
                             draw::kGraOltcTransformer};
    const char* deviceNames[] = {"接地刀闸", "双绕组变压器", "三绕组变压器", "电流互感器", "电压互感器",
                                 "避雷器",   "电容器",       "直流屏",       "馈线",       "网门",
                                 "地线",     "站用变",       "接地变",       "有载调压"};
    const int deviceCount = static_cast<int>(sizeof(deviceIds) / sizeof(deviceIds[0]));
    QListWidgetItem* deviceItems[sizeof(deviceIds) / sizeof(deviceIds[0])];
    for (int i = 0; i < deviceCount; ++i) {
        deviceItems[i] = 0;
    }
    for (int row = 0; row < library_->count(); ++row) {
        QListWidgetItem* item = library_->item(row);
        if (!item) {
            continue;
        }
        for (int i = 0; i < deviceCount; ++i) {
            if (item->data(Qt::UserRole).toInt() == deviceIds[i] && item->text() == utf8(deviceNames[i])) {
                deviceItems[i] = item;
            }
        }
    }
    for (int i = 0; i < deviceCount; ++i) {
        if (!deviceItems[i]) {
            if (error) {
                *error = tr("图元列表缺少") + utf8(deviceNames[i]);
            }
            return false;
        }
    }
    const std::vector<draw::ElementBind> beforePlace = editing_.elements;
    for (int i = 0; i < deviceCount; ++i) {
        onLibraryActivated(deviceItems[i]);
        if (elementRow_ != placedRow || static_cast<int>(editing_.elements.size()) != placedCount ||
            static_cast<int>(beforePlace.size()) != placedCount) {
            if (error) {
                *error = tr("放置改动了当前图元以外的内容");
            }
            return false;
        }
        const draw::ElementBind& nowPlaced = editing_.elements[static_cast<size_t>(placedRow)];
        const draw::ElementBind& wasPlaced = beforePlace[static_cast<size_t>(placedRow)];
        if (nowPlaced.elemId != placedId || nowPlaced.sigType != placedSig || nowPlaced.signalId != placedSignal ||
            nowPlaced.elemId != wasPlaced.elemId || nowPlaced.sigType != wasPlaced.sigType ||
            nowPlaced.signalId != wasPlaced.signalId || nowPlaced.x != wasPlaced.x || nowPlaced.y != wasPlaced.y) {
            if (error) {
                *error = tr("放置改动了当前图元以外的内容");
            }
            return false;
        }
        for (int elem = 0; elem < placedCount; ++elem) {
            if (elem == placedRow) {
                continue;
            }
            const draw::ElementBind& now = editing_.elements[static_cast<size_t>(elem)];
            const draw::ElementBind& was = beforePlace[static_cast<size_t>(elem)];
            if (now.elemId != was.elemId || now.graId != was.graId || now.sigType != was.sigType ||
                now.signalId != was.signalId || now.x != was.x || now.y != was.y) {
                if (error) {
                    *error = tr("放置改动了当前图元以外的内容");
                }
                return false;
            }
        }
        const QModelIndex nameIndex = elementModel_->index(placedRow, 1);
        if (nowPlaced.graId != deviceIds[i] ||
            elementModel_->data(nameIndex, Qt::DisplayRole).toString() != utf8(deviceNames[i])) {
            if (error) {
                *error = tr("没有放到画面图元 ") + utf8(deviceNames[i]);
            }
            return false;
        }
        const QImage deviceShot = canvas_->renderItem(placedId);
        int deviceDark = 0;
        for (int y = 0; y < deviceShot.height(); ++y) {
            for (int x = 0; x < deviceShot.width(); ++x) {
                if (qGray(deviceShot.pixel(x, y)) < 180) {
                    ++deviceDark;
                }
            }
        }
        if (deviceShot.isNull() || deviceDark < 20) {
            if (error) {
                *error = tr("放置不可见 ") + utf8(deviceNames[i]);
            }
            return false;
        }
    }
    return render_symbol_sheet(error);
}
