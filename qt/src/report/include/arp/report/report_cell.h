#ifndef ARP_REPORT_REPORT_CELL_H
#define ARP_REPORT_REPORT_CELL_H

#include "arp/report/report_constants.h"
#include "arp/report/report_schema.h"

#include <QString>

namespace arp {
namespace report {

struct ReportCell {
    int row;
    int col;
    qint64 cellId;
    int cellType;
    int sigType;
    int valueType;
    qint64 signalId;
    qint64 linkId;
    qint64 offsetTime;
    int decimalPlaces;
    QString text;
    QString formula;
    QString displayText;
    bool missing;
    bool hasError;

    ReportCell()
        : row(0)
        , col(0)
        , cellId(0)
        , cellType(kCellTypeText)
        , sigType(0)
        , valueType(kValueTypeRealtime)
        , signalId(0)
        , linkId(0)
        , offsetTime(0)
        , decimalPlaces(1)
        , missing(false)
        , hasError(false)
    {
    }

    QString runDisplay() const
    {
        if (missing || hasError) {
            return QString::fromLatin1(kMissingDisplay);
        }
        if (!displayText.isEmpty()) {
            return displayText;
        }
        return text;
    }

    QString cellKey() const
    {
        return colLetter(col) + QString::number(row + 1);
    }

    static QString colLetter(int colIndex);
    static bool parseCellRef(const QString &ref, int *rowOut, int *colOut);
};

} // namespace report
} // namespace arp

#endif
