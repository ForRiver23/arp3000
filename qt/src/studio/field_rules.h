#ifndef ARP_STUDIO_FIELD_RULES_H
#define ARP_STUDIO_FIELD_RULES_H

#include "schema.h"
#include "studio_style.h"

#include <QStringList>

namespace arp {
namespace studio {

bool isPasswordColumn(const QString& table, const QString& column);
bool isHiddenAddress(const QString& table, const QString& column);
QString passwordMark();
QString scrubStoredValue(const QString& table, const QString& column, const QString& value);
QString passwordDisplay(const QString& stored);
QString commitPassword(const QString& original, const QString& typed, bool clearFlag);
StudioTone toneForCell(const QString& column, const QString& value);
QString presentationText(const ColumnDef& column, const QString& table, const QString& stored);
QStringList studioMessageCategories();


}  // namespace studio
}  // namespace arp

#endif
