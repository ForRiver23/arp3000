#include "excel_parser.h"
#include "csv_parser.h"
#include "import_translate.h"

#include <QFileInfo>

namespace arp {
namespace import {

bool ExcelParser::parseFile(const QString &path, ImportDocument *document, QString *errorMessage)
{
    const QFileInfo info(path);
    const QString suffix = info.suffix().toLower();
    if (suffix == QLatin1String("csv") || suffix == QLatin1String("txt")) {
        return CsvParser::parseFile(path, document, errorMessage);
    }
    if (suffix == QLatin1String("xlsx")) {
        if (document != 0) {
            document->setSourceKind(ImportSourceKind::Excel);
            document->setSourcePath(path);
        }
        if (errorMessage != 0) {
            *errorMessage = importTr("请将 Excel 另存为 UTF-8 CSV 后导入，或选用示例 CSV");
        }
        return false;
    }
    if (errorMessage != 0) {
        *errorMessage = importTr("不支持的表格格式");
    }
    return false;
}

} // namespace import
} // namespace arp
