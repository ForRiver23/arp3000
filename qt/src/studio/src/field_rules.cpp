#include "field_rules.h"

#include "column_labels.h"
#include "studio_ui.h"

namespace arp {
namespace studio {

namespace {

bool fail(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
    return false;
}

bool readIntCell(const TableDef &def, const QVector<QString> &row, const char *col, qint64 *out) {
    const int idx = def.indexOf(QLatin1String(col));
    if (idx < 0 || idx >= row.size()) {
        return false;
    }
    const QString text = row.at(idx).trimmed();
    if (text.isEmpty()) {
        if (out != nullptr) {
            *out = 0;
        }
        return true;
    }
    bool ok = false;
    const QString canon = canonicalInteger(text, &ok);
    if (!ok) {
        return false;
    }
    const qint64 val = canon.toLongLong(&ok);
    if (ok && out != nullptr) {
        *out = val;
    }
    return ok;
}

bool readDoubleCell(const TableDef &def, const QVector<QString> &row, const char *col,
                    double *out) {
    const int idx = def.indexOf(QLatin1String(col));
    if (idx < 0 || idx >= row.size()) {
        return false;
    }
    const QString text = row.at(idx).trimmed();
    if (text.isEmpty()) {
        if (out != nullptr) {
            *out = 0.0;
        }
        return true;
    }
    bool ok = false;
    const double val = text.toDouble(&ok);
    if (ok && out != nullptr) {
        *out = val;
    }
    return ok;
}

}  // namespace

bool isPasswordColumn(const QString &table, const QString &column) {
    return table == QLatin1String("CFGSYSUSER") && column == QLatin1String("PASSWORD");
}

QString passwordDisplay(const QString &stored) {
    return stored.trimmed().isEmpty() ? StudioUi::tr("未设置") : StudioUi::tr("已设置");
}

bool checkField(const QString &table, const ColumnDef &column, bool primaryKey,
                const QString &value, QString *normalized, QString *error) {
    QString text = value.trimmed();
    const QString label = columnLabel(column.name);
    switch (column.kind) {
    case ColumnKind::Number:
        if (text.isEmpty()) {
            if (column.notNull || primaryKey) {
                return fail(error, StudioUi::tr("%1 不能为空").arg(label));
            }
            break;
        } else {
            bool ok = false;
            text = primaryKey ? canonicalInteger(text, &ok) : canonicalNumber(text, &ok);
            if (!ok) {
                return fail(error, primaryKey ? StudioUi::tr("%1 应为整数").arg(label)
                                              : StudioUi::tr("%1 应为数字").arg(label));
            }
        }
        break;
    case ColumnKind::Date:
        if (!isDateText(text)) {
            return fail(error, StudioUi::tr("%1 的日期格式应为 yyyy-MM-dd 或 yyyy-MM-dd HH:mm:ss")
                                   .arg(label));
        }
        break;
    case ColumnKind::Text:
        if (text.isEmpty() && column.notNull && !isPasswordColumn(table, column.name)) {
            return fail(error, StudioUi::tr("%1 不能为空").arg(label));
        }
        if (column.length > 0 && text.toUtf8().size() > column.length) {
            return fail(error, StudioUi::tr("%1 超出长度 %2 字节").arg(label).arg(column.length));
        }
        break;
    case ColumnKind::Blob:
        text = value;
        break;
    }
    if (normalized != nullptr) {
        *normalized = text;
    }
    return true;
}

QString blankValue(const ColumnDef &column) {
    if (column.hasDefault) {
        return column.defaultValue;
    }
    return column.notNull && column.kind == ColumnKind::Number ? QStringLiteral("0") : QString();
}

QString presentationText(const ColumnDef &column, const QString &table, const QString &stored) {
    if (isPasswordColumn(table, column.name)) {
        return passwordDisplay(stored);
    }
    if (column.kind == ColumnKind::Blob) {
        return stored.isEmpty() ? QString() : StudioUi::tr("二进制");
    }
    return stored;
}

QStringList checkSignalRowRules(const QString &table, const QVector<QString> &row) {
    QStringList problems;
    const TableDef *def = findTable(table);
    if (def == nullptr || row.size() != def->columns.size()) {
        return problems;
    }

    if (table == QLatin1String("RTANALOG")) {
        qint64 prop = 0;
        if (readIntCell(*def, row, "PROPERTY", &prop) && (prop & 0x08) != 0 && (prop & 0x01) != 0) {
            problems.append(StudioUi::tr("信号属性 PROPERTY 中计算量(0x08)与通道采集(0x01)互斥"));
        }
        qint64 mask = 0;
        if (!readIntCell(*def, row, "ALARMAVAILBLE", &mask) || mask < 0 || mask > 0x1F) {
            problems.append(
                StudioUi::tr("越限告警使能 ALARMAVAILBLE 应为 0..31 的 5 "
                             "位掩码（0x01上限/0x02下限/0x04上上限/0x08下下限/0x10差值）"));
            return problems;
        }
        const bool enTop = (mask & 0x01) != 0;
        const bool enBot = (mask & 0x02) != 0;
        const bool enHi = (mask & 0x04) != 0;
        const bool enLo = (mask & 0x08) != 0;
        const bool enChg = (mask & 0x10) != 0;

        double hi = 0.0;
        double top = 0.0;
        double bot = 0.0;
        double lo = 0.0;
        double hiD = 0.0;
        double topD = 0.0;
        double botD = 0.0;
        double loD = 0.0;
        double chg = 0.0;
        readDoubleCell(*def, row, "ALARMHITOP", &hi);
        readDoubleCell(*def, row, "ALARMTOP", &top);
        readDoubleCell(*def, row, "ALARMBOTTOM", &bot);
        readDoubleCell(*def, row, "ALARMLOWBOTTOM", &lo);
        readDoubleCell(*def, row, "ALARMHITOPDEATH", &hiD);
        readDoubleCell(*def, row, "ALARMTOPDEATH", &topD);
        readDoubleCell(*def, row, "ALARMBOTTOMDEATH", &botD);
        readDoubleCell(*def, row, "ALARMLOWBOTTOMDEATH", &loD);
        readDoubleCell(*def, row, "ALARMCHANGEVALUE", &chg);

        if ((enHi && hiD < 0.0) || (enTop && topD < 0.0) || (enBot && botD < 0.0) ||
            (enLo && loD < 0.0)) {
            problems.append(StudioUi::tr("越限告警死区不能为负数"));
        }
        // 已投入限值必须严格满足 上上限 > 上限 > 下限 > 下下限。
        struct BoundEntry {
            bool enabled;
            double value;
            const char *name;
        };
        const BoundEntry bounds[] = {
            {enHi, hi, QT_TRANSLATE_NOOP("StudioUi", "上上限")},
            {enTop, top, QT_TRANSLATE_NOOP("StudioUi", "上限")},
            {enBot, bot, QT_TRANSLATE_NOOP("StudioUi", "下限")},
            {enLo, lo, QT_TRANSLATE_NOOP("StudioUi", "下下限")},
        };
        int prev = -1;
        for (int i = 0; i < 4; ++i) {
            if (!bounds[i].enabled) {
                continue;
            }
            if (prev >= 0 && !(bounds[prev].value > bounds[i].value)) {
                problems.append(StudioUi::tr("已投入越限值不满足严格递增：%1(%2) 必须大于 %3(%4)")
                                    .arg(StudioUi::tr(bounds[prev].name))
                                    .arg(bounds[prev].value)
                                    .arg(StudioUi::tr(bounds[i].name))
                                    .arg(bounds[i].value));
            }
            prev = i;
        }
        if (enTop && enBot && (top - topD) < (bot + botD)) {
            problems.append(
                StudioUi::tr("上限死区与下限死区重叠（上限-上限死区=%1 小于 下限+下限死区=%2）")
                    .arg(top - topD)
                    .arg(bot + botD));
        }
        if (enChg && chg <= 0.0) {
            problems.append(
                StudioUi::tr("投入差值告警(0x10)时，差值越限值 ALARMCHANGEVALUE 必须大于 0"));
        }
        return problems;
    }

    if (table == QLatin1String("RTDIGITAL")) {
        qint64 prop = 0;
        if (readIntCell(*def, row, "PROPERTY", &prop) &&
            (((prop & 0x08) != 0) || ((prop & 0x80) != 0)) && (prop & 0x01) != 0) {
            problems.append(StudioUi::tr(
                "遥信属性 PROPERTY 中计算量(0x08)/特殊合成(0x80)与通道采集(0x01)互斥"));
        }
        qint64 openMask = 0;
        if (!readIntCell(*def, row, "ALARMFLAGOPEN", &openMask) || openMask < 0 ||
            openMask > 0x0F) {
            problems.append(StudioUi::tr("分告警标志 ALARMFLAGOPEN 应为 0..15 的 4 位掩码"));
        }
        qint64 closeMask = 0;
        if (!readIntCell(*def, row, "ALARMFLAGCLOSE", &closeMask) || closeMask < 0 ||
            closeMask > 0x0F) {
            problems.append(StudioUi::tr("合告警标志 ALARMFLAGCLOSE 应为 0..15 的 4 位掩码"));
        }
        qint64 delayOn = 0;
        qint64 filterOn = 0;
        readIntCell(*def, row, "DELAYALARMONFLAG", &delayOn);
        readIntCell(*def, row, "FILTERALARMONFLAG", &filterOn);
        if (delayOn != 0 && filterOn != 0) {
            problems.append(StudioUi::tr(
                "延时告警（DELAYALARMONFLAG）与计次过滤（FILTERALARMONFLAG）严格互斥"));
        }
        return problems;
    }

    if (table == QLatin1String("RTPOWER")) {
        qint64 prop = 0;
        if (readIntCell(*def, row, "PROPERTY", &prop) && (prop & 0x08) != 0 && (prop & 0x01) != 0) {
            problems.append(StudioUi::tr("遥脉属性 PROPERTY 中计算量(0x08)与通道采集(0x01)互斥"));
        }
    }
    return problems;
}

QString formatAlarmAvailableMask(int mask) {
    if (mask <= 0) {
        return StudioUi::tr("未投入");
    }
    QStringList parts;
    if ((mask & 0x01) != 0) {
        parts.append(StudioUi::tr("上限"));
    }
    if ((mask & 0x02) != 0) {
        parts.append(StudioUi::tr("下限"));
    }
    if ((mask & 0x04) != 0) {
        parts.append(StudioUi::tr("上上限"));
    }
    if ((mask & 0x08) != 0) {
        parts.append(StudioUi::tr("下下限"));
    }
    if ((mask & 0x10) != 0) {
        parts.append(StudioUi::tr("差值"));
    }
    return parts.join(QLatin1Char('|'));
}

QString formatDigitalAlarmFlagMask(int mask) {
    if (mask <= 0) {
        return StudioUi::tr("无");
    }
    QStringList parts;
    if ((mask & 0x01) != 0) {
        parts.append(StudioUi::tr("推画面"));
    }
    if ((mask & 0x02) != 0) {
        parts.append(StudioUi::tr("闪烁"));
    }
    if ((mask & 0x04) != 0) {
        parts.append(StudioUi::tr("告警窗"));
    }
    if ((mask & 0x08) != 0) {
        parts.append(StudioUi::tr("光字牌"));
    }
    return parts.join(QLatin1Char('|'));
}

QString formatSignalPropertyMask(int mask, bool isDigital) {
    if (mask <= 0) {
        return StudioUi::tr("无");
    }
    QStringList parts;
    if ((mask & 0x01) != 0) {
        parts.append(StudioUi::tr("通道采集"));
    }
    if ((mask & 0x02) != 0) {
        parts.append(StudioUi::tr("设备状态"));
    }
    if ((mask & 0x04) != 0) {
        parts.append(StudioUi::tr("网络状态"));
    }
    if ((mask & 0x08) != 0) {
        parts.append(StudioUi::tr("计算量"));
    }
    if ((mask & 0x10) != 0) {
        parts.append(StudioUi::tr("配置存储"));
    }
    if ((mask & 0x20) != 0) {
        parts.append(StudioUi::tr("取反"));
    }
    if (isDigital && (mask & 0x40) != 0) {
        parts.append(StudioUi::tr("五防钥匙"));
    }
    if (isDigital && (mask & 0x80) != 0) {
        parts.append(StudioUi::tr("特殊合成"));
    }
    return parts.join(QLatin1Char('|'));
}

}  // namespace studio
}  // namespace arp
