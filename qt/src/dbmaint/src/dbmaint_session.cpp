#include "dbmaint_session.h"

#include "dbmaint_text.h"

#include <QByteArray>
#include <QVector>

namespace arp {
namespace dbmaint {

namespace {

bool setError(QString *errorMessage, const QString &text)
{
    if (errorMessage != 0) {
        *errorMessage = text;
    }
    return false;
}

struct CollectState {
    SqlResult *result;
    int maxRows;
    bool failed;
    QString error;
};

int collectRow(void *userData,
               int columnCount,
               const char *const *columnNames,
               const char *const *values)
{
    CollectState *state = static_cast<CollectState *>(userData);
    if (state == 0 || state->result == 0) {
        return 1;
    }
    if (columnCount < 0) {
        state->failed = true;
        state->error = trLine("查询结果列数无效");
        return 1;
    }
    if (state->result->columns.isEmpty()) {
        for (int i = 0; i < columnCount; ++i) {
            const char *name = (columnNames != 0) ? columnNames[i] : 0;
            state->result->columns.append(name == 0 ? QString() : QString::fromUtf8(name));
        }
    }
    if (state->maxRows >= 0 && state->result->rows.size() >= state->maxRows) {
        return 1;
    }
    QVector<SqlValue> row;
    for (int i = 0; i < columnCount; ++i) {
        const char *value = (values != 0) ? values[i] : 0;
        if (value == 0) {
            row.append(SqlValue::null());
        } else {
            row.append(SqlValue::fromText(QString::fromUtf8(value)));
        }
    }
    state->result->rows.append(row);
    return 0;
}

} // namespace

bool collectQuery(Session *session,
                  const QString &sql,
                  SqlResult *result,
                  int maxRows,
                  QString *errorMessage)
{
    if (session == 0 || result == 0) {
        return setError(errorMessage, trLine("会话或结果为空"));
    }
    result->columns.clear();
    result->rows.clear();
    CollectState state;
    state.result = result;
    state.maxRows = maxRows;
    state.failed = false;
    if (!session->query(sql, collectRow, &state, errorMessage)) {
        return false;
    }
    if (state.failed) {
        return setError(errorMessage, state.error);
    }
    return true;
}

} // namespace dbmaint
} // namespace arp
