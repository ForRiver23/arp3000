#ifndef ARP_STUDIO_STORE_H
#define ARP_STUDIO_STORE_H

#include "selection.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVector>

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

    bool loadInitial(QString* error);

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

    QHash<QString, QVector<QVector<QString> > > m_rows;
    QVector<MessageRecord> m_messages;
    DbSettings m_db;
    QString m_source;
    bool m_silent;
    QSet<QString> m_replaced;
    int m_externalTouches;
    bool m_externalMessage;
};

#endif
