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
        if (column.length > 0 && text.size() > column.length) {
            return fail(error, StudioUi::tr("%1 超出长度 %2").arg(label).arg(column.length));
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

QString presentationText(const ColumnDef &column, const QString &table, const QString &stored) {
    if (isPasswordColumn(table, column.name)) {
        return passwordDisplay(stored);
    }
    if (column.kind == ColumnKind::Blob) {
        return stored.isEmpty() ? QString() : StudioUi::tr("二进制");
    }
    return stored;
}

}  // namespace studio
}  // namespace arp
