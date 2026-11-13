#include "arp/report/report_cell.h"

namespace arp {
namespace report {

QString ReportCell::colLetter(int colIndex)
{
    QString result;
    int value = colIndex;
    do {
        result.prepend(QChar(static_cast<ushort>('A' + (value % 26))));
        value = value / 26 - 1;
    } while (value >= 0);
    return result;
}

bool ReportCell::parseCellRef(const QString &ref, int *rowOut, int *colOut)
{
    if (rowOut == 0 || colOut == 0) {
        return false;
    }
    QString letters;
    QString digits;
    for (int i = 0; i < ref.size(); ++i) {
        const QChar ch = ref.at(i);
        if (ch.isLetter()) {
            letters.append(ch.toUpper());
        } else if (ch.isDigit()) {
            digits.append(ch);
        } else {
            return false;
        }
    }
    if (letters.isEmpty() || digits.isEmpty()) {
        return false;
    }
    int col = 0;
    for (int i = 0; i < letters.size(); ++i) {
        col = col * 26 + (letters.at(i).unicode() - static_cast<ushort>('A') + 1);
    }
    *colOut = col - 1;
    *rowOut = digits.toInt() - 1;
    return *rowOut >= 0 && *colOut >= 0;
}

} // namespace report
} // namespace arp
