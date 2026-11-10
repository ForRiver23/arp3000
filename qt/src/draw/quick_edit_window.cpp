#include "quick_edit_window.h"

#include "diagram_canvas.h"
#include "arp/symbols/symbol_kind.h"
#include "sig_type.h"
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
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableView>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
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

// 窄栏装不下整列时，把列缩进视口并靠省略号显示，完整文字留在 tooltip。
void clampTableToViewport(QTableView* view) {
    if (!view || !view->model() || !view->viewport()) {
        return;
    }
    QHeaderView* header = view->horizontalHeader();
    if (!header) {
        return;
    }
    const int columns = view->model()->columnCount();
    if (columns <= 0 || columns > 16) {
        return;
    }
    int current[16];
    int sum = 0;
    for (int column = 0; column < columns; ++column) {
        current[column] = header->sectionSize(column);
        sum += current[column];
    }
    const int viewW = view->viewport()->width();
    if (viewW < 48 || sum <= viewW) {
        return;
    }
    const int floor = 16;
    int widths[16];
    int assigned = 0;
    for (int column = 0; column < columns; ++column) {
        int width = current[column] * viewW / sum;
        if (width < floor) {
            width = floor;
        }
        widths[column] = width;
        assigned += width;
    }
    if (assigned > viewW) {
        return;
    }
    int leftover = viewW - assigned;
    for (int column = 0; column < columns && leftover > 0; ++column) {
        const int room = current[column] - widths[column];
        if (room <= 0) {
            continue;
        }
        const int add = room < leftover ? room : leftover;
        widths[column] += add;
        leftover -= add;
    }
    for (int column = 0; column < columns; ++column) {
        header->resizeSection(column, widths[column]);
    }
}

// resizeColumnsToContents 只按表头定宽。列宽取表头、单元格 sizeHint 和正文里的较大值；视口更窄时改为省略。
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
    clampTableToViewport(view);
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
    form->setContentsMargins(4, 4, 4, 4);
    form->setHorizontalSpacing(4);
    form->setVerticalSpacing(4);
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
    if (bottom < 48) {
        bottom = 48;
        top = total - bottom;
    }
    if (top < 48) {
        top = 48;
    }
    QList<int> sizes;
    sizes << top << bottom;
    split->setSizes(sizes);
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
        const int textWidth = QFontMetrics(box->font()).horizontalAdvance(box->title()) + 32;
        const int floor = qMax(textWidth, box->minimumSizeHint().width());
        if (floor > box->minimumWidth()) {
            box->setMinimumWidth(floor);
        }
        box->setToolTip(box->title());
        box->setAlignment(Qt::AlignLeft);
    }
}

void pinGroupTitle(QGroupBox* box) {
    if (!box || box->title().isEmpty()) {
        return;
    }
    box->setAlignment(Qt::AlignLeft);
    box->setToolTip(box->title());
    const int textWidth = QFontMetrics(box->font()).horizontalAdvance(box->title()) + 32;
    if (textWidth > box->minimumWidth()) {
        box->setMinimumWidth(textWidth);
    }
}

void tipFormLabels(QFormLayout* form) {
    if (!form) {
        return;
    }
    for (int row = 0; row < form->rowCount(); ++row) {
        QLayoutItem* item = form->itemAt(row, QFormLayout::LabelRole);
        QLabel* label = item ? qobject_cast<QLabel*>(item->widget()) : 0;
        if (!label || label->text().isEmpty()) {
            continue;
        }
        label->setToolTip(label->text());
        const int textWidth = label->fontMetrics().horizontalAdvance(label->text());
        if (textWidth > label->minimumWidth()) {
            label->setMinimumWidth(textWidth);
        }
    }
}

bool groupTitleDrawn(QGroupBox* box, QString* error) {
    if (!box || box->title().isEmpty()) {
        if (error) {
            *error = QuickEditWindow::tr("分组标题缺失");
        }
        return false;
    }
    const QFontMetrics metrics(box->font());
    const int textWidth = metrics.horizontalAdvance(box->title());
    if (box->width() < textWidth + 8 || box->height() < metrics.height()) {
        if (error) {
            *error = QuickEditWindow::tr("分组标题被裁切 ") + box->title();
        }
        return false;
    }
    const QImage image = box->grab().toImage();
    const int band = qMin(metrics.height() + 6, image.height());
    const int left = 4;
    const int right = qMin(image.width(), left + textWidth + 16);
    int dark = 0;
    if (!image.isNull() && band > 0 && right > left) {
        for (int y = 0; y < band; ++y) {
            for (int x = left; x < right; ++x) {
                if (qGray(image.pixel(x, y)) < 96) {
                    ++dark;
                }
            }
        }
    }
    if (dark < 12) {
        if (error) {
            *error = QuickEditWindow::tr("分组标题被裁切 ") + box->title();
        }
        return false;
    }
    return true;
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
        if (orientation != Qt::Horizontal || (role != Qt::DisplayRole && role != Qt::ToolTipRole)) {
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
        if (role != Qt::DisplayRole && role != Qt::ToolTipRole) {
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
        if (orientation != Qt::Horizontal || (role != Qt::DisplayRole && role != Qt::ToolTipRole)) {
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
        if (role != Qt::DisplayRole && role != Qt::ToolTipRole) {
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
      logToggle_(0),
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
    tightenLayout(root, 4, 4);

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
    toolBar->setContentsMargins(0, 0, 0, 0);
    if (toolBar->layout()) {
        toolBar->layout()->setContentsMargins(4, 0, 4, 0);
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
        tables[i]->setTextElideMode(Qt::ElideRight);
        tables[i]->setWordWrap(false);
        const int rowHeight = tables[i]->fontMetrics().height() + 6;
        tables[i]->verticalHeader()->setDefaultSectionSize(rowHeight);
        tables[i]->verticalHeader()->setMinimumSectionSize(rowHeight);
        tables[i]->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
        tables[i]->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        tables[i]->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        tables[i]->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        tables[i]->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        tables[i]->setFrameShape(QFrame::NoFrame);
        tables[i]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        tables[i]->setMinimumHeight(0);
        QHeaderView* header = tables[i]->horizontalHeader();
        header->setTextElideMode(Qt::ElideRight);
        header->setStretchLastSection(false);
        header->setSectionResizeMode(QHeaderView::Interactive);
        header->setMinimumSectionSize(24);
    }

    library_ = new QListWidget(central);
    library_->setObjectName("symbolLibrary");
    library_->setViewMode(QListView::ListMode);
    library_->setIconSize(QSize(40, 40));
    library_->setFrameShape(QFrame::NoFrame);
    library_->setSpacing(0);
    library_->setTextElideMode(Qt::ElideRight);
    library_->setWordWrap(false);
    library_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    library_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    library_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    library_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    library_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    library_->setMinimumWidth(0);
    library_->setMinimumHeight(0);

    canvas_ = new DiagramCanvas(central);
    QLabel* canvasHint = new QLabel(tr("选中图元后改绑定和常用属性。拖动只改画面内容，保存才写回。"), central);
    canvasHint->setObjectName("canvasHint");
    canvasHint->setWordWrap(true);
    canvasHint->setMargin(0);
    canvasHint->setContentsMargins(4, 0, 4, 0);
    canvasHint->setToolTip(canvasHint->text());
    canvasHint->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);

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
    tipFormLabels(pictureForm);

    QGroupBox* bindBox = new QGroupBox(tr("图元绑定"), central);
    QFormLayout* bindForm = new QFormLayout(bindBox);
    bindForm->setRowWrapPolicy(QFormLayout::DontWrapRows);
    tightenForm(bindForm);
    bindForm->addRow(tr("图元"), symbolCombo_);
    bindForm->addRow(tr("四遥"), sigCombo_);
    bindForm->addRow(tr("测点"), pointCombo_);
    tipFormLabels(bindForm);

    QGroupBox* attrBox = new QGroupBox(tr("常用属性"), central);
    attrForm_ = new QFormLayout(attrBox);
    attrForm_->setRowWrapPolicy(QFormLayout::DontWrapRows);
    tightenForm(attrForm_);

    QWidget* formHost = new QWidget(central);
    QVBoxLayout* formLayout = new QVBoxLayout(formHost);
    tightenLayout(formLayout, 4, 4);
    formLayout->addWidget(pictureBox);
    formLayout->addWidget(bindBox);
    formLayout->addWidget(attrBox);
    formLayout->addStretch(1);
    formLayout->setSizeConstraint(QLayout::SetMinimumSize);
    QScrollArea* scroll = new QScrollArea(central);
    scroll->setObjectName("attrScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setWidget(formHost);
    scroll->viewport()->setAutoFillBackground(false);
    formHost->setAutoFillBackground(false);
    scroll->setMinimumWidth(0);
    scroll->setMinimumHeight(0);
    scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    fitAttributeHost(scroll);

    logView_ = new QPlainTextEdit(central);
    logView_->setObjectName("writeLog");
    logView_->setFrameShape(QFrame::NoFrame);
    logView_->setReadOnly(true);
    logView_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    QGroupBox* picturePane = new QGroupBox(tr("画面"), central);
    picturePane->setObjectName("pictureListBox");
    QVBoxLayout* pictureLayout = new QVBoxLayout(picturePane);
    tightenLayout(pictureLayout, 0, 0);
    pictureLayout->addWidget(pictureView_, 1);
    pinGroupTitle(picturePane);
    picturePane->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    QGroupBox* libraryPane = new QGroupBox(tr("图元库"), central);
    libraryPane->setObjectName("libraryBox");
    QVBoxLayout* libraryLayout = new QVBoxLayout(libraryPane);
    tightenLayout(libraryLayout, 0, 0);
    libraryLayout->addWidget(library_, 1);
    pinGroupTitle(libraryPane);
    libraryPane->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    QWidget* canvasPane = new QWidget(central);
    QVBoxLayout* canvasLayout = new QVBoxLayout(canvasPane);
    tightenLayout(canvasLayout, 4, 4);
    QLabel* canvasTitle = new QLabel(tr("接线"), canvasPane);
    canvasTitle->setMargin(0);
    canvasTitle->setToolTip(canvasTitle->text());
    canvasTitle->setMinimumWidth(canvasTitle->fontMetrics().horizontalAdvance(canvasTitle->text()));
    canvasLayout->addWidget(canvasTitle);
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
    canvasScroll->setMinimumHeight(0);
    canvasScroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    canvasLayout->addWidget(canvasScroll, 1);

    QGroupBox* elementPane = new QGroupBox(tr("画面图元"), central);
    elementPane->setObjectName("elementBox");
    QVBoxLayout* elementLayout = new QVBoxLayout(elementPane);
    tightenLayout(elementLayout, 0, 0);
    elementLayout->addWidget(elementView_, 1);
    pinGroupTitle(elementPane);
    elementPane->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    QWidget* editorPane = new QWidget(central);
    QVBoxLayout* editorLayout = new QVBoxLayout(editorPane);
    tightenLayout(editorLayout, 0, 0);
    editorLayout->addWidget(scroll, 1);
    editorPane->setMinimumWidth(0);
    editorPane->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    QWidget* logPane = new QWidget(central);
    logPane->setObjectName("writeLogPane");
    QVBoxLayout* logLayout = new QVBoxLayout(logPane);
    tightenLayout(logLayout, 0, 0);
    logToggle_ = new QToolButton(logPane);
    logToggle_->setObjectName("writeLogToggle");
    logToggle_->setText(tr("写回记录"));
    logToggle_->setToolTip(tr("写回记录"));
    logToggle_->setCheckable(true);
    logToggle_->setChecked(false);
    logToggle_->setAutoRaise(true);
    logToggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    logToggle_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    logToggle_->setMinimumHeight(logToggle_->fontMetrics().height() + 6);
    logView_->setMaximumHeight(120);
    logView_->setMinimumHeight(0);
    logView_->setVisible(false);
    logLayout->addWidget(logToggle_);
    logLayout->addWidget(logView_);
    logPane->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    QSplitter* left = new QSplitter(Qt::Vertical, central);
    left->setObjectName("librarySplit");
    left->addWidget(picturePane);
    left->addWidget(libraryPane);
    left->setStretchFactor(0, 1);
    left->setStretchFactor(1, 2);
    left->setChildrenCollapsible(true);
    left->setCollapsible(0, true);
    left->setCollapsible(1, true);
    left->setOpaqueResize(true);
    left->setHandleWidth(4);
    left->setContentsMargins(0, 0, 0, 0);
    left->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    QWidget* leftHost = new QWidget(central);
    leftHost->setObjectName("libraryColumn");
    leftHost->setMinimumWidth(160);
    leftHost->setMaximumWidth(260);
    leftHost->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    QVBoxLayout* leftHostLayout = new QVBoxLayout(leftHost);
    tightenLayout(leftHostLayout, 0, 0);
    leftHostLayout->addWidget(left);

    QSplitter* center = new QSplitter(Qt::Vertical, central);
    center->setObjectName("canvasSplit");
    center->addWidget(canvasPane);
    center->addWidget(elementPane);
    center->setStretchFactor(0, 5);
    center->setStretchFactor(1, 2);
    center->setChildrenCollapsible(true);
    center->setCollapsible(0, false);
    center->setCollapsible(1, true);
    center->setOpaqueResize(true);
    center->setHandleWidth(4);
    center->setContentsMargins(0, 0, 0, 0);

    QSplitter* right = new QSplitter(Qt::Vertical, central);
    right->setObjectName("attrSplit");
    right->addWidget(editorPane);
    right->addWidget(logPane);
    right->setStretchFactor(0, 1);
    right->setStretchFactor(1, 0);
    right->setChildrenCollapsible(true);
    right->setCollapsible(0, true);
    right->setCollapsible(1, true);
    right->setOpaqueResize(true);
    right->setHandleWidth(4);
    right->setContentsMargins(0, 0, 0, 0);
    right->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);

    QWidget* rightHost = new QWidget(central);
    rightHost->setObjectName("attrColumn");
    rightHost->setMinimumWidth(200);
    rightHost->setMaximumWidth(320);
    rightHost->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    QVBoxLayout* rightHostLayout = new QVBoxLayout(rightHost);
    tightenLayout(rightHostLayout, 0, 0);
    rightHostLayout->addWidget(right);

    QSplitter* outer = new QSplitter(Qt::Horizontal, central);
    outer->setObjectName("drawSplit");
    outer->addWidget(leftHost);
    outer->addWidget(center);
    outer->addWidget(rightHost);
    outer->setStretchFactor(0, 0);
    outer->setStretchFactor(1, 1);
    outer->setStretchFactor(2, 0);
    outer->setChildrenCollapsible(false);
    outer->setCollapsible(0, false);
    outer->setCollapsible(1, false);
    outer->setCollapsible(2, false);
    outer->setOpaqueResize(true);
    outer->setHandleWidth(4);
    outer->setContentsMargins(0, 0, 0, 0);
    center->setMinimumWidth(0);

    ContentScrollArea* pageScroll = new ContentScrollArea(central);
    pageScroll->setObjectName("pageScroll");
    pageScroll->setFrameShape(QFrame::NoFrame);
    // 外层按子栏 minimumWidth 之和垫高分割条。视口更窄时出滚动条，不把子控件压到最小尺寸以下。
    pageScroll->setWidgetResizable(true);
    pageScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    pageScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    pageScroll->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    pageScroll->setWidget(outer);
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
    connect(logToggle_, &QToolButton::toggled, this, &QuickEditWindow::onWriteLogToggled);
    onWriteLogToggled(false);
    setStatus(tr("就绪。保存后写回画面。"), "statusNormal");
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
        fitTableColumns(pictureView_);
        fitTableColumns(elementView_);
    });
}

void QuickEditWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    fitTableColumns(pictureView_);
    fitTableColumns(elementView_);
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
    int leftW = 200;
    int rightW = 260;
    if (leftW + rightW >= total) {
        leftW = 160;
        rightW = 200;
    }
    if (leftW + rightW > total) {
        leftW = total > 0 ? total / 2 : 0;
        rightW = total - leftW;
    }
    if (leftW < 0) {
        leftW = 0;
    }
    if (rightW < 0) {
        rightW = 0;
    }
    const int centerW = total - leftW - rightW;
    QList<int> widths;
    widths << leftW << centerW << rightW;
    outer->setSizes(widths);
    QSplitter* pictureSplit = findChild<QSplitter*>("librarySplit");
    QSplitter* canvasSplit = findChild<QSplitter*>("canvasSplit");
    QSplitter* attrSplit = findChild<QSplitter*>("attrSplit");
    int pictureNeed = 72;
    if (pictureView_ && pictureView_->model()) {
        const int rows = pictureView_->model()->rowCount();
        const int rowHeight = rows > 0 ? pictureView_->rowHeight(0) : 24;
        pictureNeed = pictureView_->horizontalHeader()->height() + rowHeight * (rows > 0 ? rows : 1) + 4;
    }
    packVertical(pictureSplit, pictureSplit && pictureSplit->height() > 0
                                   ? pictureNeed * 100 / pictureSplit->height()
                                   : 28);
    packVertical(canvasSplit, 76);
    if (attrSplit && attrSplit->count() == 2 && attrSplit->height() > 80) {
        QWidget* logPane = attrSplit->widget(1);
        int logH = logPane ? logPane->maximumHeight() : 28;
        if (logH < 24) {
            logH = 24;
        }
        if (logH > 120) {
            logH = 120;
        }
        const int totalV = attrSplit->height() - attrSplit->handleWidth();
        int top = totalV - logH;
        if (top < 48) {
            top = 48;
            logH = totalV - top;
        }
        if (logH < 0) {
            logH = 0;
        }
        QList<int> logSizes;
        logSizes << top << logH;
        attrSplit->setSizes(logSizes);
    }
}

void QuickEditWindow::setStatus(const QString& text, const QString& role) {
    statusLabel_->setObjectName(role);
    statusLabel_->setText(text);
    statusLabel_->style()->unpolish(statusLabel_);
    statusLabel_->style()->polish(statusLabel_);
}

void QuickEditWindow::onWriteLogToggled(bool open) {
    if (!logView_ || !logToggle_) {
        return;
    }
    logView_->setMaximumHeight(120);
    logView_->setVisible(open);
    logToggle_->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
    QWidget* pane = findChild<QWidget*>("writeLogPane");
    if (!pane) {
        return;
    }
    const int header = qMax(logToggle_->sizeHint().height(), logToggle_->minimumHeight());
    const int collapsed = qMax(header, logToggle_->fontMetrics().height() + 6);
    pane->setMinimumHeight(qMin(collapsed, 120));
    pane->setMaximumHeight(open ? 120 : qMin(collapsed, 120));
    QSplitter* attrSplit = findChild<QSplitter*>("attrSplit");
    if (!attrSplit || attrSplit->count() != 2 || attrSplit->height() < 80) {
        return;
    }
    int logH = pane->maximumHeight();
    const int total = attrSplit->height() - attrSplit->handleWidth();
    if (logH > total - 48) {
        logH = qMax(24, total - 48);
    }
    QList<int> sizes;
    sizes << (total - logH) << logH;
    attrSplit->setSizes(sizes);
}

void QuickEditWindow::refreshChoiceTips() {
    if (symbolCombo_) {
        symbolCombo_->setToolTip(symbolCombo_->currentText());
    }
    if (pointCombo_) {
        pointCombo_->setToolTip(pointCombo_->currentText());
    }
    if (!sigCombo_) {
        return;
    }
    const QString hint = tr("遥调写入已有点表 ARPSET（遥设）");
    const QString current = sigCombo_->currentText();
    sigCombo_->setToolTip(current.isEmpty() ? hint : current + QString("\n") + hint);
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
        if (symbols[i].graId == arp::symbols::SymbolKindRemoteControl) {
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
        } else if (symbols[i].grpId == arp::symbols::kGrpRunStatus) {
            group = tr("运行状态");
        } else if (symbols[i].grpId == arp::symbols::kGrpFourRemote) {
            group = tr("四遥显示");
        }
        QString tip = graName + QString("\n") + group;
        const QString remark = utf8(symbols[i].remark);
        if (!remark.isEmpty()) {
            tip += QString("\n") + remark;
        }
        if (!hint.isEmpty() && !tip.contains(hint)) {
            tip += QString("\n") + hint;
        }
        item->setToolTip(tip);
        symbolCombo_->addItem(graName, symbols[i].graId);
        if (!hint.isEmpty()) {
            symbolCombo_->setItemData(symbolCombo_->count() - 1, tip, Qt::ToolTipRole);
        }
    }
    refreshChoiceTips();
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
    picNameLabel_->setToolTip(picNameLabel_->text());
    fileNameLabel_->setText(utf8(editing_.picFileName));
    fileNameLabel_->setToolTip(fileNameLabel_->text());
    siteLabel_->setText(QString::number(editing_.siteId));
    siteLabel_->setToolTip(siteLabel_->text());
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
    refreshChoiceTips();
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
            const QString caption = attributeCaption(attrs[i].column);
            QLabel* captionLabel = new QLabel(caption, attrForm_->parentWidget());
            captionLabel->setToolTip(caption);
            const int captionWidth = captionLabel->fontMetrics().horizontalAdvance(caption);
            if (captionWidth > captionLabel->minimumWidth()) {
                captionLabel->setMinimumWidth(captionWidth);
            }
            QLineEdit* edit = new QLineEdit(attrForm_->parentWidget());
            edit->setObjectName(QString("attr_") + attrs[i].column);
            connect(edit, &QLineEdit::textChanged, this, &QuickEditWindow::onMetaEdited);
            connect(edit, &QLineEdit::textChanged, edit, [edit, caption](const QString& text) {
                edit->setToolTip(text.isEmpty() ? caption : caption + QString("\n") + text);
            });
            std::map<std::string, std::string>::const_iterator found = values.find(attrs[i].column);
            if (found != values.end()) {
                edit->setText(utf8(found->second));
            } else {
                edit->setToolTip(caption);
            }
            attrForm_->addRow(captionLabel, edit);
        }
    }
    tipFormLabels(attrForm_);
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
    refreshChoiceTips();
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
    refreshChoiceTips();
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
    refreshChoiceTips();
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
    refreshChoiceTips();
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
    refreshChoiceTips();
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
    if (remarkEdit_) {
        remarkEdit_->setToolTip(remarkEdit_->text());
    }
    if (typeEdit_) {
        typeEdit_->setToolTip(typeEdit_->text());
    }
    if (versionEdit_) {
        versionEdit_->setToolTip(versionEdit_->text());
    }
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
        setStatus(tr("没有改动，未写回。"), "statusMaintain");
        return;
    }
    dirty_ = false;
    reloadViews();
    setStatus(tr("已写回。修改标志=") + QString::number(result.version.modifyFlag) + tr("，修改结果=") +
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
    if (statusLabel_->text().contains(QString("arp_db")) || statusLabel_->text().contains(QString("DBMODIFYVERSION")) ||
        statusLabel_->text().contains(QString("Session::exec"))) {
        if (error) {
            *error = tr("底栏仍是开发者语句");
        }
        return false;
    }
    QLayout* rootLayout = centralWidget() ? centralWidget()->layout() : 0;
    const QMargins rootMargins = rootLayout ? rootLayout->contentsMargins() : QMargins();
    if (!rootLayout || rootLayout->spacing() != 4 || rootMargins.left() != 4 || rootMargins.top() != 4 ||
        rootMargins.right() != 4 || rootMargins.bottom() != 4) {
        if (error) {
            *error = tr("根边距不是 4");
        }
        return false;
    }
    const int rowH = pictureView_->fontMetrics().height() + 6;
    if (pictureView_->verticalHeader()->defaultSectionSize() != rowH ||
        elementView_->verticalHeader()->defaultSectionSize() != rowH) {
        if (error) {
            *error = tr("表行高不对");
        }
        return false;
    }
    QWidget* logPane = findChild<QWidget*>("writeLogPane");
    QToolButton* logToggle = findChild<QToolButton*>("writeLogToggle");
    if (!logView_ || !logView_->isHidden() || logView_->maximumHeight() != 120 || !logPane ||
        logPane->maximumHeight() > 120 || !logToggle || logToggle->isChecked() || logToggle->text() != tr("写回记录")) {
        if (error) {
            *error = tr("写回记录没有默认折叠");
        }
        return false;
    }
    showPicture(0);
    const int catalogIds[] = {arp::symbols::SymbolKindRemoteLocal, arp::symbols::SymbolKindNetStatus, arp::symbols::SymbolKindAnalogDisplay,
                              arp::symbols::SymbolKindRemoteControl, arp::symbols::SymbolKindSetpoint};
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
    if (!statusLabel_->text().contains(utf8("修改标志=1")) || !statusLabel_->text().contains(utf8("修改结果=0")) ||
        statusLabel_->text().contains(QString("版本通道")) || statusLabel_->text().contains(QString("DBMODIFYVERSION")) ||
        statusLabel_->text().contains(QString("Session::exec"))) {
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
    if (!statusLabel_->text().contains(utf8("没有改动")) || statusLabel_->text().contains(QString("版本通道")) ||
        statusLabel_->text().contains(QString("DBMODIFYVERSION")) ||
        statusLabel_->text().contains(QString("Session::exec"))) {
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
    QSplitter* wideSplit = findChild<QSplitter*>("drawSplit");
    if (!wideSplit || wideSplit->count() != 3 || wideSplit->handleWidth() != 4 || !wideSplit->handle(1) ||
        !wideSplit->handle(2) || wideSplit->isCollapsible(0) || wideSplit->isCollapsible(1) ||
        wideSplit->isCollapsible(2)) {
        if (error) {
            *error = tr("三栏分割不对");
        }
        return false;
    }
    QWidget* leftPane = wideSplit->widget(0);
    QWidget* rightPane = wideSplit->widget(2);
    if (!leftPane || !rightPane || leftPane->minimumWidth() != 160 || leftPane->maximumWidth() != 260 ||
        rightPane->minimumWidth() != 200 || rightPane->maximumWidth() != 320) {
        if (error) {
            *error = tr("侧栏宽度不在范围内");
        }
        return false;
    }
    const QList<int> paneWidths = wideSplit->sizes();
    if (paneWidths.size() != 3 || paneWidths.at(0) < 160 || paneWidths.at(0) > 260 || paneWidths.at(2) < 200 ||
        paneWidths.at(2) > 320 || paneWidths.at(1) <= paneWidths.at(0) + paneWidths.at(2)) {
        if (error) {
            *error = tr("主画布占比不够");
        }
        return false;
    }
    resize(1680, 900);
    QApplication::processEvents();
    const QList<int> grown = wideSplit->sizes();
    if (grown.size() != 3 || grown.at(0) < 160 || grown.at(0) > 260 || grown.at(2) < 200 || grown.at(2) > 320 ||
        grown.at(1) <= paneWidths.at(1) || grown.at(0) > paneWidths.at(0) + 4 || grown.at(2) > paneWidths.at(2) + 4) {
        if (error) {
            *error = tr("三栏拉伸不对");
        }
        return false;
    }
    const int shownRow = pictureView_->fontMetrics().height() + 6;
    if ((pictureView_->model()->rowCount() > 0 && pictureView_->rowHeight(0) != shownRow) ||
        (elementView_->model()->rowCount() > 0 && elementView_->rowHeight(0) != shownRow)) {
        if (error) {
            *error = tr("表行高不对");
        }
        return false;
    }
    QList<QGroupBox*> chromeBoxes;
    chromeBoxes << findChild<QGroupBox*>("pictureListBox") << findChild<QGroupBox*>("libraryBox")
                << findChild<QGroupBox*>("elementBox");
    const QList<QGroupBox*> allBoxes = findChildren<QGroupBox*>();
    for (int i = 0; i < allBoxes.size(); ++i) {
        QGroupBox* box = allBoxes.at(i);
        if (box && (box->title() == tr("图元绑定") || box->title() == tr("常用属性"))) {
            chromeBoxes << box;
        }
    }
    for (int i = 0; i < chromeBoxes.size(); ++i) {
        if (!groupTitleDrawn(chromeBoxes.at(i), error)) {
            return false;
        }
    }
    if (!logToggle || !logToggle->isVisible() ||
        logToggle->width() < logToggle->fontMetrics().horizontalAdvance(logToggle->text())) {
        if (error) {
            *error = tr("写回记录标题被裁切");
        }
        return false;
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
    QLabel* canvasHint = findChild<QLabel*>("canvasHint");
    if (!canvasHint || !canvasHint->toolTip().contains(tr("保存才写回")) ||
        canvasHint->height() + 2 < canvasHint->sizeHint().height()) {
        if (error) {
            *error = tr("提示被裁切");
        }
        return false;
    }
    QTableView* headerViews[2] = {pictureView_, elementView_};
    for (int viewIndex = 0; viewIndex < 2; ++viewIndex) {
        QTableView* view = headerViews[viewIndex];
        QFontMetrics metrics(view->horizontalHeader()->font());
        for (int column = 0; column < view->model()->columnCount(); ++column) {
            const QString title = view->model()->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
            const QString tip = view->model()->headerData(column, Qt::Horizontal, Qt::ToolTipRole).toString();
            const int need = metrics.horizontalAdvance(title) + 16;
            const bool elided = view->horizontalHeader()->textElideMode() != Qt::ElideNone && tip.contains(title);
            if (view->horizontalHeader()->sectionSize(column) < need && !elided) {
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
        bool tipped = true;
        for (int row = 0; row < pictureModel_->rowCount(); ++row) {
            const QString remarkText =
                pictureModel_->data(pictureModel_->index(row, remarkColumn), Qt::DisplayRole).toString();
            const QString tip = pictureModel_->data(pictureModel_->index(row, remarkColumn), Qt::ToolTipRole).toString();
            if (pictureView_->columnWidth(remarkColumn) < remarkMetrics.horizontalAdvance(remarkText) &&
                !tip.contains(remarkText)) {
                tipped = false;
            }
        }
        if (!tipped || pictureView_->textElideMode() == Qt::ElideNone) {
            if (error) {
                *error = tr("备注列被裁切");
            }
            return false;
        }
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
    const int placeIds[] = {arp::symbols::SymbolKindRemoteLocal, arp::symbols::SymbolKindNetStatus, arp::symbols::SymbolKindAnalogDisplay,
                            arp::symbols::SymbolKindRemoteControl, arp::symbols::SymbolKindSetpoint};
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
        if (placeIds[i] == arp::symbols::SymbolKindRemoteControl &&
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
    const int deviceIds[] = {arp::symbols::SymbolKindEarthingSwitch, arp::symbols::SymbolKindTransformer2, arp::symbols::SymbolKindTransformer3,
                             arp::symbols::SymbolKindCurrentTransformer, arp::symbols::SymbolKindVoltageTransformer, arp::symbols::SymbolKindArrester,
                             arp::symbols::SymbolKindCapacitor, arp::symbols::SymbolKindDcPanel, arp::symbols::SymbolKindFeeder, arp::symbols::SymbolKindBayDoor,
                             arp::symbols::SymbolKindGroundWire, arp::symbols::SymbolKindStationTransformer, arp::symbols::SymbolKindGroundingTransformer,
                             arp::symbols::SymbolKindOltcTransformer};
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
