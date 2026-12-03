#include "arp/realtime/realtime_table_model.h"

#include "arp/realtime/memory_store.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"

#include <QBrush>
#include <QColor>
#include <QGuiApplication>
#include <QPalette>
#include <QStringList>

namespace arp {

namespace {

// 品质位与 scada/include/arp/scada/quality.h 一致。本模块不链 arp_scada，只抄位值，两边要一起改。
const qint64 kQualityOverflow = 0x01;
const qint64 kQualityBlocked = 0x10;
const qint64 kQualitySubstituted = 0x20;
const qint64 kQualityNonTopical = 0x40;
const qint64 kQualityInvalid = 0x80;
const qint64 kQualityTest = 0x100;
const qint64 kQualityMask = kQualityOverflow | kQualityBlocked | kQualitySubstituted
                            | kQualityNonTopical | kQualityInvalid | kQualityTest;

// 遥信告警信号类型，取值与 client/src/alarm_feed.h 一致（暂定，待现场确认）。
const qint64 kSignalTypeAccident = 0;
const qint64 kSignalTypeForecast = 1;
const qint64 kSignalTypeNotice = 2;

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

// 品质异常的颜色：无效和过期按断链紫灰；闭锁、人工置数、测试按检修蓝；溢出按告警红。
ui::StatusTone qualityTone(qint64 bits)
{
    if ((bits & (kQualityInvalid | kQualityNonTopical)) != 0) {
        return ui::StatusTone::CommBreak;
    }
    if ((bits & (kQualityBlocked | kQualitySubstituted | kQualityTest)) != 0) {
        return ui::StatusTone::Maintenance;
    }
    return ui::StatusTone::Alarm;
}

// 品质、越限处于正常状态时的绿色着色（浅底深绿字 / 暗底亮绿字）。
QVariant normalStatusBrush(int role, const QPalette &palette)
{
    const bool paper = ui::Palette::isPaper(palette);
    if (role == Qt::BackgroundRole) {
        return QBrush(paper ? QColor(220, 252, 231) : QColor(20, 68, 40));
    }
    return QBrush(paper ? QColor(21, 128, 61) : QColor(110, 231, 150));
}

// 遥信告警信号类型的颜色：事故红，预告低色，告知用检修色。只着字色，不着底色。
bool knownSignalType(qint64 type)
{
    return type == kSignalTypeAccident || type == kSignalTypeForecast || type == kSignalTypeNotice;
}

ui::StatusTone signalTypeTone(qint64 type)
{
    if (type == kSignalTypeAccident) {
        return ui::StatusTone::Alarm;
    }
    if (type == kSignalTypeForecast) {
        return ui::StatusTone::LowAlarm;
    }
    return ui::StatusTone::Maintenance;
}

QVariant toneBrush(int role, const QPalette &palette, ui::StatusTone tone)
{
    if (role == Qt::BackgroundRole) {
        return QBrush(ui::StatusColors::background(palette, tone, true));
    }
    return QBrush(ui::StatusColors::foreground(palette, tone, true));
}

bool tintColumn(const char *name)
{
    return qstrcmp(name, "EVENTNAME") == 0 || qstrcmp(name, "BREAKVALUE") == 0
           || qstrcmp(name, "BREAKLIMITTYPE") == 0;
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
    : QAbstractTableModel(parent), store_(store), kind_(kind), m_manual(0)
{
    if (store_ != 0) {
        connect(store_, &MemoryStore::tableAboutToReset, this,
                &RealtimeTableModel::onTableAboutToReset);
        connect(store_, &MemoryStore::tableReset, this, &RealtimeTableModel::onTableReset);
    }
}

void RealtimeTableModel::setManualStates(const QHash<qint64, int> *states)
{
    m_manual = states;
    refreshManual();
}

void RealtimeTableModel::refreshManual()
{
    if (rowCount() > 0 && columnCount() > 0) {
        emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
    }
}

// 品质位：断面里的 STATUS，加上人工状态带来的置数（Substituted）或封锁（Blocked）位。
qint64 RealtimeTableModel::qualityOf(int row) const
{
    qint64 bits = store_->cellByName(kind_, row, "STATUS").toLongLong();
    const char *idName = 0;
    if (kind_ == TableKind::Analog) {
        idName = "YCSIGNALID";
    } else if (kind_ == TableKind::Digital) {
        idName = "YXSIGNALID";
    } else if (kind_ == TableKind::Power) {
        idName = "YMSIGNALID";
    }
    if (m_manual != 0 && idName != 0) {
        const int state = m_manual->value(store_->cellByName(kind_, row, idName).toLongLong(), 0);
        if (state == 1) {
            bits |= kQualitySubstituted;
        } else if (state == 2) {
            bits |= kQualityBlocked;
        }
    }
    return bits & kQualityMask;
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
    if (role == kUnackedRole) {
        return kind_ == TableKind::Digital
               && store_->isUnacked(store_->cellByName(kind_, row, "YXSIGNALID").toLongLong());
    }
    if (role == Qt::ToolTipRole && hoverLimitCell(column)) {
        return limitTooltip(row);
    }
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        return displayText(row, column);
    }
    if (role == Qt::TextAlignmentRole) {
        const ColumnSpec &field = tableSpec(kind_).columns[column];
        if (isMonitorTable(kind_) &&
            (qstrcmp(field.name, "BAYID") == 0 || qstrcmp(field.name, "UNITID") == 0)) {
            return int(Qt::AlignLeft | Qt::AlignVCenter);
        }
        if (field.kind == ColumnKind::Integer || field.kind == ColumnKind::Real) {
            return int(Qt::AlignRight | Qt::AlignVCenter);
        }
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    }
    if (role == Qt::BackgroundRole || role == Qt::ForegroundRole) {
        if (isMonitorTable(kind_)) {
            return monitorColor(row, column, role);
        }
        // 越限告警页：只有未复归的越限行着色。
        const char *name = tableSpec(kind_).columns[column].name;
        if (kind_ != TableKind::BreakLimit || !tintColumn(name)) {
            return QVariant();
        }
        const AlarmTone tone = alarmTone(row);
        if (tone == AlarmTone::None) {
            return QVariant();
        }
        const ui::StatusTone status = tone == AlarmTone::Low ? ui::StatusTone::LowAlarm : ui::StatusTone::Alarm;
        const QPalette palette = QGuiApplication::palette();
        return toneBrush(role, palette, status);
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
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        return headerText(field);
    }
    if (role == Qt::UserRole) {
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

void RealtimeTableModel::onTableAboutToReset(int tableKind)
{
    if (tableKind == static_cast<int>(kind_)) {
        beginResetModel();
    }
}

void RealtimeTableModel::onTableReset(int tableKind)
{
    if (tableKind == static_cast<int>(kind_)) {
        endResetModel();
    }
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
    if (isMonitorTable(kind_) && field.kind == ColumnKind::Real) {
        return monitorReal(row, field, value);
    }
    if (field.kind == ColumnKind::Real) {
        QString text = formatReal(value.toDouble());
        if (qstrcmp(field.name, "BREAKVALUE") == 0) {
            const QString unit = unitText(row);
            if (!unit.isEmpty()) {
                text = tr("%1 %2").arg(text, unit);
            }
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
    if (isMonitorTable(kind_)) {
        QString text;
        if (monitorInteger(row, field.name, number, &text)) {
            return text;
        }
    }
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
    // 越限类型取值同 scada 的越限状态：1 越上限、2 越下限、3 越上上限、4 越下下限、5 变化越限。
    if (qstrcmp(field.name, "BREAKLIMITTYPE") == 0) {
        if (number == 1) {
            return tr("越上限");
        }
        if (number == 2) {
            return tr("超下限");
        }
        if (number == 3) {
            return tr("越上上限");
        }
        if (number == 4) {
            return tr("越下下限");
        }
        if (number == 5) {
            return tr("变化越限");
        }
    }
    if (yesNoColumn(field.name) && (number == 0 || number == 1)) {
        return number == 0 ? tr("否") : tr("是");
    }
    return QString::number(number);
}

// 遥测和遥脉的实时值：按小数位格式化，量纲名称从 SIGUNITNAMEID 取，取不到就不带单位。
QString RealtimeTableModel::monitorReal(int row, const ColumnSpec &field,
                                        const QVariant &value) const
{
    QString text = formatReal(value.toDouble());
    if (qstrcmp(field.name, "REALVALUE") == 0 || qstrcmp(field.name, "CUMULATEVALUE") == 0) {
        const QString unit = monitorUnit(row);
        if (!unit.isEmpty()) {
            text = tr("%1 %2").arg(text, unit);
        }
    }
    return text;
}

// 监视页的整数列：间隔名称、装置名称、品质标签、越限标签、遥信状态、告警级别。其余整数列返回假，走通用格式。
bool RealtimeTableModel::monitorInteger(int row, const char *name, qint64 number,
                                        QString *text) const
{
    if (qstrcmp(name, "BAYID") == 0) {
        *text = store_->bayName(number);
        return true;
    }
    if (qstrcmp(name, "UNITID") == 0) {
        const QString dev = store_->deviceName(number);
        *text = !dev.isEmpty() ? dev : (number > 0 ? QString::number(number) : QString());
        return true;
    }
    if (qstrcmp(name, "STATUS") == 0) {
        *text = qualityLabel(qualityOf(row));
        return true;
    }
    if (qstrcmp(name, "BREAKLIMIT") == 0) {
        *text = limitLabel(limitState(row));
        return true;
    }
    if (qstrcmp(name, "ALARMSIGNALTYPE") == 0) {
        *text = signalTypeText(number);
        return true;
    }
    if (kind_ == TableKind::Digital && qstrcmp(name, "REALVALUE") == 0) {
        if (number == 1) {
            *text = tr("合");
        } else if (number == 0) {
            *text = tr("分");
        } else {
            *text = tr("不定");
        }
        return true;
    }
    return false;
}

// 监视页的颜色：品质标签（正常绿、异常按等级着色）、遥信状态、越限标签（正常绿、高限红、低限/变化琥珀）、告警级别。
QVariant RealtimeTableModel::monitorColor(int row, int column, int role) const
{
    const char *name = tableSpec(kind_).columns[column].name;
    const QPalette palette = QGuiApplication::palette();
    const qint64 bits = qualityOf(row);

    if (qstrcmp(name, "STATUS") == 0) {
        if (bits == 0) {
            return normalStatusBrush(role, palette);
        }
        return toneBrush(role, palette, qualityTone(bits));
    }
    if (role == Qt::ForegroundRole && qstrcmp(name, "REALVALUE") == 0) {
        // 品质异常时值文字变灰。
        if (bits != 0) {
            return QBrush(palette.color(QPalette::Disabled, QPalette::Text));
        }
        if (kind_ == TableKind::Digital) {
            const qint64 state = store_->cellByName(kind_, row, "REALVALUE").toLongLong();
            if (state == 1) {
                return QBrush(ui::SymbolColors::closed());
            }
            if (state == 0) {
                return QBrush(ui::SymbolColors::open());
            }
            return QBrush(ui::SymbolColors::indeterminate());
        }
        return QVariant();
    }
    if (kind_ == TableKind::Analog && qstrcmp(name, "BREAKLIMIT") == 0) {
        const LimitState state = limitState(row);
        if (state == LimitState::Normal) {
            return normalStatusBrush(role, palette);
        }
        const bool high = state == LimitState::High || state == LimitState::HighHigh;
        return toneBrush(role, palette, high ? ui::StatusTone::Alarm : ui::StatusTone::LowAlarm);
    }
    if (kind_ == TableKind::Digital && qstrcmp(name, "ALARMSIGNALTYPE") == 0) {
        if (role != Qt::ForegroundRole) {
            return QVariant();
        }
        const qint64 type = store_->cellByName(kind_, row, "ALARMSIGNALTYPE").toLongLong();
        if (!knownSignalType(type)) {
            return QVariant();
        }
        return toneBrush(role, palette, signalTypeTone(type));
    }
    return QVariant();
}

// 遥测的实时值和越限标志两列悬浮时，列出限值和当前越限状态。
bool RealtimeTableModel::hoverLimitCell(int column) const
{
    if (kind_ != TableKind::Analog) {
        return false;
    }
    const char *name = tableSpec(kind_).columns[column].name;
    return qstrcmp(name, "REALVALUE") == 0 || qstrcmp(name, "BREAKLIMIT") == 0;
}

// 表头：监视页里间隔写「间隔」、装置写「装置」、加系数写「偏移」，其余用规格里的中文名。
QString RealtimeTableModel::headerText(const ColumnSpec &field) const
{
    if (isMonitorTable(kind_)) {
        if (qstrcmp(field.name, "BAYID") == 0) {
            return tr("间隔");
        }
        if (qstrcmp(field.name, "UNITID") == 0) {
            return tr("装置");
        }
        if (qstrcmp(field.name, "ADDPARA") == 0) {
            return tr("偏移");
        }
    }
    return tr(field.header);
}

RealtimeTableModel::AlarmTone RealtimeTableModel::alarmTone(int row) const
{
    if (kind_ != TableKind::BreakLimit) {
        return AlarmTone::None;
    }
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

// 遥测的越限状态。BREAKLIMIT 是 scada 写进断面的结果：0 正常、1 越上限、2 越下限、3 越上上限、
// 4 越下下限、5 变化越限；不认识的非零值按实时值落在哪一档定名。
RealtimeTableModel::LimitState RealtimeTableModel::limitState(int row) const
{
    switch (store_->cellByName(kind_, row, "BREAKLIMIT").toLongLong()) {
    case 0:
        return LimitState::Normal;
    case 1:
        return LimitState::High;
    case 2:
        return LimitState::Low;
    case 3:
        return LimitState::HighHigh;
    case 4:
        return LimitState::LowLow;
    case 5:
        return LimitState::Change;
    default:
        break;
    }
    const double value = store_->cellByName(kind_, row, "REALVALUE").toDouble();
    const double bottom = store_->cellByName(kind_, row, "ALARMBOTTOM").toDouble();
    const double lowLow = store_->cellByName(kind_, row, "ALARMLOWBOTTOM").toDouble();
    const double hitop = store_->cellByName(kind_, row, "ALARMHITOP").toDouble();
    if (lowLow > 0.0 && value <= lowLow) {
        return LimitState::LowLow;
    }
    if (value < bottom) {
        return LimitState::Low;
    }
    if (hitop > 0.0 && value >= hitop) {
        return LimitState::HighHigh;
    }
    return LimitState::High;
}

QString RealtimeTableModel::limitLabel(LimitState state) const
{
    switch (state) {
    case LimitState::High:
        return tr("越上限");
    case LimitState::HighHigh:
        return tr("越上上限");
    case LimitState::Low:
        return tr("越下限");
    case LimitState::LowLow:
        return tr("越下下限");
    case LimitState::Change:
        return tr("变化越限");
    case LimitState::Normal:
        break;
    }
    return tr("正常");
}

// 悬浮内容：每行一个限值，名称用表头的中文名，数值按显示小数位；最后一行是当前越限状态。
QString RealtimeTableModel::limitTooltip(int row) const
{
    static const char *const kLimitNames[] = {
        "ALARMTOP",        "ALARMTOPDEATH",       "ALARMHITOP",
        "ALARMHITOPDEATH", "ALARMBOTTOM",         "ALARMBOTTOMDEATH",
        "ALARMLOWBOTTOM",  "ALARMLOWBOTTOMDEATH", "ALARMCHANGEVALUE",
    };
    QStringList lines;
    const int count = int(sizeof(kLimitNames) / sizeof(kLimitNames[0]));
    for (int i = 0; i < count; ++i) {
        const int column = columnIndex(kind_, kLimitNames[i]);
        if (column < 0) {
            continue;
        }
        const double value = store_->cellByName(kind_, row, kLimitNames[i]).toDouble();
        lines.append(
            tr("%1：%2").arg(tr(tableSpec(kind_).columns[column].header), formatReal(value)));
    }
    lines.append(tr("当前：%1").arg(limitLabel(limitState(row))));
    return lines.join(QLatin1Char('\n'));
}

QString RealtimeTableModel::qualityLabel(qint64 bits) const
{
    if ((bits & kQualityInvalid) != 0) {
        return tr("无效");
    }
    if ((bits & kQualityNonTopical) != 0) {
        return tr("过期");
    }
    if ((bits & kQualitySubstituted) != 0) {
        return tr("人工置数");
    }
    if ((bits & kQualityBlocked) != 0) {
        return tr("封锁");
    }
    if ((bits & kQualityOverflow) != 0) {
        return tr("溢出");
    }
    if ((bits & kQualityTest) != 0) {
        return tr("测试");
    }
    return tr("正常");
}

QString RealtimeTableModel::signalTypeText(qint64 type) const
{
    if (!knownSignalType(type)) {
        return QString();
    }
    if (type == kSignalTypeAccident) {
        return tr("事故");
    }
    if (type == kSignalTypeForecast) {
        return tr("预告");
    }
    return tr("告知");
}

// 越限告警页的量纲：只按被越限的信号名称猜。遥测和遥脉已改用 SIGUNITNAMEID。
QString RealtimeTableModel::unitText(int row) const
{
    if (kind_ != TableKind::BreakLimit) {
        return QString();
    }
    const QString property = store_->cellByName(kind_, row, "SIGNALNAME").toString();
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

QString RealtimeTableModel::monitorUnit(int row) const
{
    return store_->unitName(store_->cellByName(kind_, row, "SIGUNITNAMEID").toLongLong());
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
