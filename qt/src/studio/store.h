#ifndef ARP_STUDIO_STORE_H
#define ARP_STUDIO_STORE_H

#include "selection.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVector>

namespace arp {
namespace db { class Database; }
}

namespace arp {
namespace studio {

struct MessageRecord {
    QString timeText;
    QString direction;
    QString moduleName;
    QString netName;
    QString category;
    QString hexText;
};

struct DbSettings {
    QString driver;
    QString library;
    QString host;
    QString port;
    QString databaseName;
    QString user;
};


class StudioStore : public QObject {
    Q_OBJECT
public:
    explicit StudioStore(QObject* parent = nullptr);
    ~StudioStore();

    /* 没接库时装内存示例；接库后从库里读各表。 */
    bool loadInitial(QString* error);

    /* 接库：ini 里写驱动、库和库名，口令只从 ARP_DB_PASSWORD 读。接上后增删改先写库，写成功才改缓存。 */
    bool connectDb(const QString& iniPath, QString* error);
    void disconnectDb();
    bool dbBacked() const;
    /* 接上的 arp::db::Database，不转让所有权；没有接库时为空。导入等模块用它接同一个库。 */
    arp::db::Database* database() const;

    int columnIndex(const QString& table, const QString& column) const;
    int rowCount(const QString& table) const;
    QString cell(const QString& table, int row, int column) const;
    QString cell(const QString& table, int row, const QString& column) const;
    QVector<QString> row(const QString& table, int index) const;

    QVector<QString> blankRow(const QString& table) const;
    QString suggestId(const QString& table) const;
    bool validate(const QString& table, const QVector<QString>& input, int editingRow,
                  QVector<QString>* normalized, QString* error) const;
    bool insertRow(const QString& table, const QVector<QString>& input, QString* error);
    bool updateRow(const QString& table, int index, const QVector<QString>& input, QString* error);
    bool removeRow(const QString& table, int index, QString* error);
    bool canRemove(const QString& table, int index, QString* error) const;

    bool appendSample(const QString& table, const QVector<QString>& input, QString* error);
    void appendMessage(const MessageRecord& message);
    const QVector<MessageRecord>& messages() const;

    UnitScope unitsFor(const AssetSelection& selection) const;
    bool swapHostSlave(int nodeRow, QString* error);

    DbSettings dbSettings() const;
    void setDbSettings(const DbSettings& settings);

    QString dataSourceText() const;
    void setSourceText(const QString& text);

    int externalAddRow(const QString& table);
    int externalSetCell(const QString& table, int row, const QString& column, const QString& value);
    int externalAddMessage(const MessageRecord& message);
    void externalSetDb(const DbSettings& settings);
    int externalTouches() const;

signals:
    void changed();

private:
    QVector<QString> scrubRow(const QString& table, const QVector<QString>& input) const;
    bool hasReference(const QString& table, const QString& column, const QString& id) const;
    void notifyChanged();
    bool loadTablesFromDb(QString* error);
    bool dbInsert(const QString& table, const QVector<QString>& values, QString* error);
    bool dbUpdate(const QString& table, const QString& oldId, const QVector<QString>& values, QString* error);
    bool dbDelete(const QString& table, const QString& id, QString* error);

    QHash<QString, QVector<QVector<QString> > > m_rows;
    QVector<MessageRecord> m_messages;
    DbSettings m_db;
    QString m_source;
    bool m_silent;
    QSet<QString> m_replaced;
    int m_externalTouches;
    bool m_externalMessage;
    arp::db::Database* m_arpDb;
};

}  // namespace studio
}  // namespace arp

#endif
