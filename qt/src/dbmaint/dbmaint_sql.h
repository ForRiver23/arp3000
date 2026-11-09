#ifndef ARP_DBMAINT_SQL_H
#define ARP_DBMAINT_SQL_H

#include "dbmaint_session.h"

#include <QDate>
#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace dbmaint {

bool isIntegerText(const QString &text);
bool isNumberText(const QString &text);
bool normalizeDateTime(const QString &text, QString *normalized, QString *errorMessage);

QString quoteIdent(const QString &name);
QString cutoffIso(int years, const QDate &today);
QString olderThanClause(const QString &column, const QString &cutoff);
QString countStatement(const QString &table, const QString &whereClause);
QString deleteStatement(const QString &table, const QString &whereClause);
QString selectStatement(const QString &table, const QStringList &columns, const QString &whereClause);

bool sqlLiteral(const SqlValue &value, int kind, QString *literal, QString *errorMessage);
bool insertStatement(const QString &table,
                     const QStringList &columns,
                     const QVector<int> &kinds,
                     const QVector<SqlValue> &values,
                     QString *sql,
                     QString *errorMessage);
bool updateStatement(const QString &table,
                     const QStringList &columns,
                     const QVector<int> &kinds,
                     const QVector<SqlValue> &values,
                     const QString &whereClause,
                     QString *sql,
                     QString *errorMessage);

bool readTextFile(const QString &path, QString *text, QString *errorMessage);
bool parseCsv(const QString &text,
              QStringList *headers,
              QVector<QVector<SqlValue> > *rows,
              QString *errorMessage);
bool writeCsv(const QString &path,
              const QStringList &headers,
              const QVector<QVector<SqlValue> > &rows,
              QString *errorMessage);

} // namespace dbmaint
} // namespace arp

#endif
