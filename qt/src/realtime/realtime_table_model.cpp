#include "realtime_table_model.h"

#include "memory_store.h"
#include "realtime_style.h"

#include <QBrush>
#include <QColor>

namespace arp {

namespace {

QString formatReal(double value)
{
    QString text = QString::number(value, 'f', 3);
    while (text.contains(QLatin1Char('.')) && (text.endsWith(QLatin1Char('0')) || text.endsWith(QLatin1Char('.')))) {
        const bool decimal = text.endsWith(QLatin1Char('.'));
        text.chop(1);
        if (decimal) {
            break;
        }
    }
    return text;
}

bool tintColumn(TableKind kind, const char *name)
{
    if (kind == TableKind::Analog) {
        return qstrcmp(name, "REALVALUE") == 0
            || qstrcmp(name, "BREAKLIMIT") == 0
            || qstrcmp(name, "STATUS") == 0;
    }
    if (kind == TableKind::Digital || kind == TableKind::Power) {
        return qstrcmp(name, "STATUS") == 0;
    }
    if (kind == TableKind::BreakLimit) {
        return qstrcmp(name, "EVENTNAME") == 0
            || qstrcmp(name, "BREAKVALUE") == 0
            || qstrcmp(name, "BREAKLIMITTYPE") == 0;
    }
    return false;
}

bool yesNoColumn(const char *name)
{
    static const char *const kNames[] = {
        "ALARMAVAILBLE",
        "ALARMFLASHFLAG",
        "CHANGELESSONFLAG",
        "ALARMFLAGOPEN",
        "ALARMFLAGCLOSE",
        "FILTERCOS",
        "FILTERSOE",
        "REALARMFLAG",
        "SMSSENDFLAG",
        "DELAYALARMONFLAG",
        "FILTERALARMONFLAG",
        "NEEDCHECKSTATE",
        "NEEDWFCHECK",
        "YKALLOWSTOP",
        "WFINVALIDYK"
    };
    const int count = int(sizeof(kNames) / sizeof(kNames[0]));
    for (int i = 0; i < count; ++i) {
        if (qstrcmp(name, kNames[i]) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

RealtimeTableModel::RealtimeTableModel(MemoryStore *store, TableKind kind, QObject *parent)
    : QAbstractTableModel(parent),
      store_(store),
      kind_(kind)
{
}

int RealtimeTableModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid() || store_ == 0) {
        return 0;
    }
    return store_->rowCount(kind_);
}

int RealtimeTableModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return tableSpec(kind_).columnCount;
}

QVariant RealtimeTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || store_ == 0) {
        return QVariant();
    }
    const int row = index.row();
    const int column = index.column();
    if (row < 0 || column < 0 || row >= rowCount() || column >= columnCount()) {
        return QVariant();
    }

    const QVariant raw = store_->cell(kind_, row, column);
    if (role == Qt::UserRole) {
        return raw;
    }
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        const QString text = displayText(row, column);
        return text;
    }
    if (role == Qt::TextAlignmentRole) {
        const ColumnKind kind = tableSpec(kind_).columns[column].kind;
        if (kind == ColumnKind::Integer || kind == ColumnKind::Real) {
            return int(Qt::AlignRight | Qt::AlignVCenter);
        }
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    }
    if (role == Qt::BackgroundRole || role == Qt::ForegroundRole) {
        const char *name = tableSpec(kind_).columns[column].name;
        if (!tintColumn(kind_, name)) {
            return QVariant();
        }
        if (qstrcmp(name, "STATUS") == 0) {
            // 品质异常不是越限：用通讯中断的灰紫色，与主接线图「品质无效显示灰色」一致。
            if (!qualityBad(row)) {
                return QVariant();
            }
            return QBrush(role == Qt::BackgroundRole ? realtimeInvalidBackground() : realtimeInvalidForeground());
        }
        const AlarmTone tone = alarmTone(row);
        if (tone == AlarmTone::None) {
            return QVariant();
        }
        const bool low = tone == AlarmTone::Low;
        if (role == Qt::BackgroundRole) {
            return QBrush(low ? realtimeLowAlarmBackground() : realtimeAlarmBackground());
        }
        return QBrush(low ? realtimeLowAlarmForeground() : realtimeAlarmForeground());
    }
    return QVariant();
}

QVariant RealtimeTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation == Qt::Vertical) {
        if (role == Qt::DisplayRole) {
            return section + 1;
        }
        return QVariant();
    }
    if (section < 0 || section >= columnCount()) {
        return QVariant();
    }
    const ColumnSpec &field = tableSpec(kind_).columns[section];
    if (role == Qt::DisplayRole) {
        return tr(field.header);
    }
    if (role == Qt::ToolTipRole || role == Qt::UserRole) {
        return QString::fromLatin1(field.name);
    }
    return QVariant();
}

Qt::ItemFlags RealtimeTableModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

int RealtimeTableModel::alarmRowCount() const
{
    int count = 0;
    for (int row = 0; row < rowCount(); ++row) {
        if (alarmTone(row) != AlarmTone::None) {
            ++count;
        }
    }
    return count;
}

int RealtimeTableModel::invalidRowCount() const
{
    int count = 0;
    for (int row = 0; row < rowCount(); ++row) {
        if (qualityBad(row)) {
            ++count;
        }
    }
    return count;
}

bool RealtimeTableModel::hasAlarmColumn() const
{
    return kind_ == TableKind::Analog || kind_ == TableKind::BreakLimit;
}

bool RealtimeTableModel::hasQualityColumn() const
{
    return kind_ == TableKind::Analog || kind_ == TableKind::Digital || kind_ == TableKind::Power;
}

void RealtimeTableModel::onRowUpdated(int tableKind, int row)
{
    if (tableKind != static_cast<int>(kind_)) {
        return;
    }
    if (row < 0 || row >= rowCount() || columnCount() <= 0) {
        return;
    }
    emit dataChanged(index(row, 0), index(row, columnCount() - 1));
}

QString RealtimeTableModel::displayText(int row, int column) const
{
    const ColumnSpec &field = tableSpec(kind_).columns[column];
    const QVariant value = store_->cell(kind_, row, column);
    if (field.kind == ColumnKind::Blob) {
        const QByteArray bytes = value.toByteArray();
        if (bytes.isEmpty()) {
            return tr("未配置");
        }
        return tr("已配置（%1 字节）").arg(bytes.size());
    }
    if (field.kind == ColumnKind::Time) {
        const QDateTime time = value.toDateTime();
        if (!time.isValid()) {
            return QString();
        }
        return time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
    if (field.kind == ColumnKind::Real) {
        QString text = formatReal(value.toDouble());
        if (qstrcmp(field.name, "REALVALUE") == 0
            || qstrcmp(field.name, "CUMULATEVALUE") == 0
            || qstrcmp(field.name, "BREAKVALUE") == 0) {
            const QString unit = unitText(row);
            if (!unit.isEmpty()) {
                text = tr("%1 %2").arg(text, unit);
            }
        }
        if (qstrcmp(field.name, "REALVALUE") == 0 || qstrcmp(field.name, "BREAKVALUE") == 0) {
            text = withAlarmMark(text, alarmTone(row));
        }
        return text;
    }
    if (field.kind == ColumnKind::Text) {
        QString text = value.toString();
        if (qstrcmp(field.name, "EVENTNAME") == 0) {
            text = withAlarmMark(text, alarmTone(row));
        }
        return text;
    }
    const qint64 number = value.toLongLong();
    if (qstrcmp(field.name, "FLAGACK") == 0) {
        if (number == 0) {
            return tr("未确认");
        }
        if (number == 1) {
            return tr("已确认");
        }
    }
    if (qstrcmp(field.name, "RECOVERD") == 0) {
        if (number == 0) {
            return tr("未恢复");
        }
        if (number == 1) {
            return tr("已恢复");
        }
    }
    if (qstrcmp(field.name, "STATUS") == 0) {
        if (number == 0) {
            return tr("正常");
        }
        return tr("■ 异常");
    }
    if (qstrcmp(field.name, "BREAKLIMIT") == 0) {
        if (number == 0) {
            return tr("否");
        }
        if (alarmTone(row) == AlarmTone::Low) {
            return tr("▼ 超下限");
        }
        return tr("▲ 越上限");
    }
    if (qstrcmp(field.name, "BREAKLIMITTYPE") == 0) {
        if (number == 1) {
            return tr("越上限");
        }
        if (number == 2) {
            return tr("超下限");
        }
    }
    if (yesNoColumn(field.name) && (number == 0 || number == 1)) {
        return number == 0 ? tr("否") : tr("是");
    }
    return QString::number(number);
}

RealtimeTableModel::AlarmTone RealtimeTableModel::alarmTone(int row) const
{
    if (kind_ == TableKind::Analog) {
        if (store_->cellByName(kind_, row, "BREAKLIMIT").toLongLong() == 0) {
            return AlarmTone::None;
        }
        const double value = store_->cellByName(kind_, row, "REALVALUE").toDouble();
        const double bottom = store_->cellByName(kind_, row, "ALARMBOTTOM").toDouble();
        const double lowLow = store_->cellByName(kind_, row, "ALARMLOWBOTTOM").toDouble();
        if (value < bottom || (lowLow > 0.0 && value <= lowLow)) {
            return AlarmTone::Low;
        }
        return AlarmTone::High;
    }
    if (kind_ == TableKind::BreakLimit) {
        if (store_->cellByName(kind_, row, "RECOVERD").toLongLong() != 0) {
            return AlarmTone::None;
        }
        const int type = store_->cellByName(kind_, row, "BREAKLIMITTYPE").toInt();
        const QString event = store_->cellByName(kind_, row, "EVENTNAME").toString();
        if (type == 2 || event.contains(QStringLiteral("下限"))) {
            return AlarmTone::Low;
        }
        return AlarmTone::High;
    }
    return AlarmTone::None;
}

bool RealtimeTableModel::qualityBad(int row) const
{
    if (kind_ != TableKind::Analog && kind_ != TableKind::Digital && kind_ != TableKind::Power) {
        return false;
    }
    return store_->cellByName(kind_, row, "STATUS").toLongLong() != 0;
}

QString RealtimeTableModel::unitText(int row) const
{
    QString property;
    if (kind_ == TableKind::Analog) {
        property = store_->cellByName(kind_, row, "YCPROPERTYNAME").toString();
    } else if (kind_ == TableKind::Power) {
        property = store_->cellByName(kind_, row, "YMSIGNALNAME").toString();
    } else if (kind_ == TableKind::BreakLimit) {
        property = store_->cellByName(kind_, row, "SIGNALNAME").toString();
    }
    if (property.contains(QStringLiteral("电量"))) {
        return tr("千瓦时");
    }
    if (property.contains(QStringLiteral("电压"))) {
        return tr("千伏");
    }
    if (property.contains(QStringLiteral("电流"))) {
        return tr("安");
    }
    if (property.contains(QStringLiteral("有功"))) {
        return tr("兆瓦");
    }
    if (property.contains(QStringLiteral("频率"))) {
        return tr("赫兹");
    }
    return QString();
}

QString RealtimeTableModel::withAlarmMark(const QString &text, AlarmTone tone) const
{
    if (tone == AlarmTone::Low) {
        return tr("▼ %1").arg(text);
    }
    if (tone == AlarmTone::High) {
        return tr("▲ %1").arg(text);
    }
    return text;
}

} // namespace arp
