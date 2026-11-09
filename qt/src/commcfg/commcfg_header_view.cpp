#include "commcfg_header_view.h"

#include <QFontMetrics>
#include <QIcon>
#include <QPainter>
#include <QResizeEvent>
#include <QStyle>
#include <QStyleOptionHeader>
#include <QTableView>

namespace commcfg {

namespace {

int textWidth(const QFontMetrics &metrics, const QString &text)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    return metrics.horizontalAdvance(text);
#else
    return metrics.width(text);
#endif
}

bool hasCjk(const QString &text)
{
    for (int i = 0; i < text.size(); ++i) {
        if (text.at(i).unicode() > 0x2E80) {
            return true;
        }
    }
    return false;
}

QStringList splitOnTails(const QString &text, const char *const tails[])
{
    int bestLen = 0;
    for (int i = 0; tails[i] != 0; ++i) {
        const QString suffix = QString::fromUtf8(tails[i]);
        if (text.size() <= suffix.size() + 1) {
            continue;
        }
        if (text.endsWith(suffix) && suffix.size() > bestLen) {
            bestLen = suffix.size();
        }
    }
    if (bestLen <= 0) {
        return QStringList();
    }
    QStringList lines;
    lines << text.left(text.size() - bestLen) << text.mid(text.size() - bestLen);
    return lines;
}

QStringList headerLines(const QString &text)
{
    QStringList single;
    single << text;
    if (text.size() <= 4) {
        return single;
    }
    if (hasCjk(text)) {
        static const char *tails[] = {
            "占用遥信",
            "端口区段",
            "子网掩码",
            "浮动地址",
            "备用地址",
            "网络地址",
            "网络端口",
            "端口名称",
            "端口类型",
            "绑定网络",
            "网络模式",
            "网卡状态",
            "区段",
            "遥信",
            "地址",
            "状态",
            "端口",
            "名称",
            "类型",
            "掩码",
            0
        };
        const QStringList split = splitOnTails(text, tails);
        if (!split.isEmpty()) {
            return split;
        }
        if (text.size() >= 6) {
            const int mid = text.size() / 2;
            QStringList lines;
            lines << text.left(mid) << text.mid(mid);
            return lines;
        }
        return single;
    }
    if (text.size() <= 9) {
        return single;
    }
    static const char *suffixes[] = {
        "PROTOCOLID",
        "USINGYXID",
        "NETADDRB",
        "INSECTID",
        "FLOATIP",
        "NETPORT",
        "NETADDR",
        "NETMASK",
        "NETGATE",
        "STATUS",
        0
    };
    const QStringList split = splitOnTails(text, suffixes);
    if (!split.isEmpty()) {
        return split;
    }
    const int mid = text.size() / 2;
    QStringList lines;
    lines << text.left(mid) << text.mid(mid);
    return lines;
}

int minimumSectionWidth(const QFontMetrics &metrics, const QString &text, int horizontalPad)
{
    const QStringList lines = headerLines(text);
    int inner = 0;
    for (int i = 0; i < lines.size(); ++i) {
        const int width = textWidth(metrics, lines.at(i));
        if (width > inner) {
            inner = width;
        }
    }
    return inner + horizontalPad;
}

} // namespace

CommCfgHeaderView::CommCfgHeaderView(QWidget *parent)
    : QHeaderView(Qt::Horizontal, parent),
      m_applying(false)
{
    setTextElideMode(Qt::ElideNone);
    setStretchLastSection(false);
    setDefaultAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
    setMinimumSectionSize(fontMetrics().averageCharWidth() * 3);
    setSectionResizeMode(QHeaderView::Interactive);
    connect(this, SIGNAL(sectionCountChanged(int,int)), this, SLOT(applyColumnPolicy()));
    connect(this, SIGNAL(sectionResized(int,int,int)), this, SLOT(enforceMinimum(int,int,int)));
}

int CommCfgHeaderView::horizontalPad() const
{
    const int margin = style()->pixelMetric(QStyle::PM_HeaderMargin, 0, this);
    return margin * 2 + 4;
}

int CommCfgHeaderView::verticalPad() const
{
    const int margin = style()->pixelMetric(QStyle::PM_HeaderMargin, 0, this);
    return margin * 2 + 6;
}

int CommCfgHeaderView::availableWidth() const
{
    const QTableView *view = qobject_cast<const QTableView *>(parentWidget());
    if (view && view->viewport() && view->viewport()->width() > 0) {
        return view->viewport()->width();
    }
    return width();
}

void CommCfgHeaderView::applyColumnPolicy()
{
    if (m_applying || !model()) {
        return;
    }
    const int columns = count();
    if (columns <= 0) {
        return;
    }

    m_applying = true;

    const QFontMetrics metrics(font());
    const int hPad = horizontalPad();
    const int vPad = verticalPad();
    m_minWidths.resize(columns);

    int sum = 0;
    int smallest = 0;
    for (int column = 0; column < columns; ++column) {
        const QString text = model()->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
        int width = minimumSectionWidth(metrics, text, hPad);
        const int rows = model()->rowCount();
        for (int row = 0; row < rows; ++row) {
            const QString cell = model()->data(model()->index(row, column), Qt::DisplayRole).toString();
            if (cell.isEmpty() || cell.size() > 16) {
                continue;
            }
            const int cellWidth = textWidth(metrics, cell) + hPad;
            if (cellWidth > width) {
                width = cellWidth;
            }
        }
        m_minWidths[column] = width;
        sum += width;
        if (column == 0 || width < smallest) {
            smallest = width;
        }
    }
    if (smallest > 0) {
        setMinimumSectionSize(smallest);
    }

    const int available = availableWidth();
    QVector<int> widths = m_minWidths;
    if (available > sum && columns > 0) {
        const int extra = available - sum;
        const int each = extra / columns;
        int remainder = extra % columns;
        for (int column = 0; column < columns; ++column) {
            widths[column] = m_minWidths.at(column) + each;
            if (remainder > 0) {
                widths[column] += 1;
                --remainder;
            }
        }
    }

    int usedLines = 1;
    for (int column = 0; column < columns; ++column) {
        resizeSection(column, widths.at(column));
        const QString text = model()->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
        const int lines = headerLines(text).size();
        if (lines > usedLines) {
            usedLines = lines;
        }
    }

    const int headerHeight = metrics.lineSpacing() * usedLines + vPad;
    if (height() != headerHeight) {
        setFixedHeight(headerHeight);
    }

    m_applying = false;
}

void CommCfgHeaderView::enforceMinimum(int logicalIndex, int, int newSize)
{
    if (m_applying || logicalIndex < 0 || logicalIndex >= m_minWidths.size()) {
        return;
    }
    if (newSize < m_minWidths.at(logicalIndex)) {
        m_applying = true;
        resizeSection(logicalIndex, m_minWidths.at(logicalIndex));
        m_applying = false;
    }
}

void CommCfgHeaderView::resizeEvent(QResizeEvent *event)
{
    QHeaderView::resizeEvent(event);
    applyColumnPolicy();
}

void CommCfgHeaderView::paintSection(QPainter *painter, const QRect &rect, int logicalIndex) const
{
    QStyleOptionHeader option;
    initStyleOption(&option);
    option.rect = rect;
    option.section = logicalIndex;
    option.text.clear();
    option.icon = QIcon();
    const int sections = count();
    const int visual = visualIndex(logicalIndex);
    if (sections <= 1) {
        option.position = QStyleOptionHeader::OnlyOneSection;
    } else if (visual <= 0) {
        option.position = QStyleOptionHeader::Beginning;
    } else if (visual >= sections - 1) {
        option.position = QStyleOptionHeader::End;
    } else {
        option.position = QStyleOptionHeader::Middle;
    }
    style()->drawControl(QStyle::CE_Header, &option, painter, this);

    if (!model()) {
        return;
    }
    const QString text = model()->headerData(logicalIndex, Qt::Horizontal, Qt::DisplayRole).toString();
    if (text.isEmpty()) {
        return;
    }
    const QFontMetrics metrics(font());
    const QStringList lines = headerLines(text);
    const int side = 4;
    int top = rect.top() + qMax(2, (rect.height() - metrics.lineSpacing() * lines.size()) / 2);
    painter->save();
    painter->setClipRect(rect.adjusted(1, 1, -1, -1));
    painter->setFont(font());
    painter->setPen(QColor(32, 32, 32));
    for (int i = 0; i < lines.size(); ++i) {
        const QRect lineRect(rect.left() + side, top, rect.width() - side * 2, metrics.height());
        painter->drawText(lineRect, Qt::AlignHCenter | Qt::AlignVCenter, lines.at(i));
        top += metrics.lineSpacing();
    }
    painter->restore();
}

} // namespace commcfg
