#include "field_rules.h"

#include "studio_ui.h"

bool isPasswordColumn(const QString& table, const QString& column) {
    return table == QLatin1String("CFGSYSUSER") && column == QLatin1String("PASSWORD");
}

bool isHiddenAddress(const QString& table, const QString& column) {
    if (table == QLatin1String("RTNODEINFO")) {
        return column == QLatin1String("NODEIP1")
            || column == QLatin1String("NODEIP2")
            || column == QLatin1String("NODEIP3");
    }
    if (table == QLatin1String("RTUNITINFO")) {
        return column == QLatin1String("IPA")
            || column == QLatin1String("IPB")
            || column == QLatin1String("IPC");
    }
    return false;
}

QString passwordMark() {
    return QString::fromLatin1("ARP_SET");
}

QString scrubStoredValue(const QString& table, const QString& column, const QString& value) {
    if (isHiddenAddress(table, column)) {
        return QString();
    }
    if (isPasswordColumn(table, column)) {
        if (value.trimmed().isEmpty()) {
            return QString();
        }
        return passwordMark();
    }
    return value;
}

QString passwordDisplay(const QString& stored) {
    if (stored.trimmed().isEmpty()) {
        return StudioUi::tr("Not set");
    }
    return StudioUi::tr("Set");
}

QString commitPassword(const QString& original, const QString& typed, bool clearFlag) {
    if (clearFlag) {
        return QString();
    }
    if (!typed.trimmed().isEmpty()) {
        return passwordMark();
    }
    if (original.trimmed().isEmpty()) {
        return QString();
    }
    return passwordMark();
}

StudioTone toneForCell(const QString& column, const QString& value) {
    if (value.isEmpty()) {
        return StudioTone::None;
    }
    const bool status = column == QLatin1String("CARD1STATUS")
        || column == QLatin1String("CARD2STATUS")
        || column == QLatin1String("NODESTATUS")
        || column == QLatin1String("ONLINESTATUS")
        || column == QLatin1String("ABNORMALFLASHFLAG");
    if (!status) {
        return StudioTone::None;
    }
    if (value == QLatin1String("1")) {
        if (column == QLatin1String("ABNORMALFLASHFLAG")) {
            return StudioTone::Alarm;
        }
        return StudioTone::Normal;
    }
    if (value == QLatin1String("0")) {
        if (column == QLatin1String("ABNORMALFLASHFLAG")) {
            return StudioTone::Normal;
        }
        return StudioTone::Alarm;
    }
    return StudioTone::None;
}

QString presentationText(const ColumnDef& column, const QString& table, const QString& stored) {
    if (isPasswordColumn(table, column.name)) {
        return passwordDisplay(stored);
    }
    if (column.kind == ColumnKind::Blob) {
        if (stored.isEmpty()) {
            return QString();
        }
        return StudioUi::tr("Binary");
    }
    if (table == QLatin1String("CFGCOMMPORT") && column.name == QLatin1String("PORTTYPE")) {
        if (stored == QLatin1String("1")) {
            return StudioUi::tr("1 Serial");
        }
        if (stored == QLatin1String("2")) {
            return StudioUi::tr("2 Network");
        }
        if (stored == QLatin1String("3")) {
            return StudioUi::tr("3 CAN");
        }
    }
    if (table == QLatin1String("RTNODEINFO") && column.name == QLatin1String("HOSTSLAVEPROP")) {
        if (stored == QLatin1String("1")) {
            return StudioUi::tr("1 Host");
        }
        if (stored == QLatin1String("0")) {
            return StudioUi::tr("0 Standby");
        }
    }
    if (table == QLatin1String("RTNODEINFO") && column.name == QLatin1String("BDOUBLENET")) {
        if (stored == QLatin1String("1")) {
            return StudioUi::tr("1 Dual network");
        }
        if (stored == QLatin1String("0")) {
            return StudioUi::tr("0 Single network");
        }
    }
    return stored;
}

QStringList studioMessageCategories() {
    QStringList categories;
    categories << StudioUi::tr("Telemetry");
    categories << StudioUi::tr("Status");
    categories << StudioUi::tr("Pulse");
    categories << StudioUi::tr("Command");
    categories << StudioUi::tr("Change");
    categories << StudioUi::tr("SOE");
    categories << StudioUi::tr("Self-check");
    categories << StudioUi::tr("Protection event");
    categories << StudioUi::tr("Raw data");
    return categories;
}
