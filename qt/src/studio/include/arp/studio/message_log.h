#ifndef ARP_STUDIO_MESSAGE_LOG_H
#define ARP_STUDIO_MESSAGE_LOG_H

#include "arp/studio/export.h"

#include <QAbstractTableModel>
#include <QDateTime>
#include <QString>
#include <QVector>

namespace arp {
namespace studio {

/* 信息输出的级别：提示、警告、错误。 */
enum class MessageLevel { Info, Warning, Error };

/* 信息输出的一行。pageKey、objectKey 指出处：双击时打开 pageKey 的页并定位到 objectKey。 */
struct MessageEntry {
    int sequence = 0;
    QDateTime time;
    MessageLevel level = MessageLevel::Info;
    QString module;
    QString text;
    QString pageKey;
    QString objectKey;
};

/*
 * 信息输出模型，五列：序号、时间、级别、模块、信息内容。
 * 只给级别一列上色（arp_ui 的状态色），其余列用调色板的正文色。
 * 超过 kMaxEntries 行时丢掉最早的行，序号继续递增。
 */
class ARP_STUDIO_CORE_EXPORT MessageLog : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { ColumnSequence, ColumnTime, ColumnLevel, ColumnModule, ColumnText, ColumnCount };
    static const int kMaxEntries = 5000;

    explicit MessageLog(QObject *parent = nullptr);

    void append(MessageLevel level, const QString &module, const QString &text,
                const QString &pageKey = QString(), const QString &objectKey = QString());
    void clear();
    const MessageEntry &entry(int row) const;
    int count(MessageLevel level) const;

    static QString levelText(MessageLevel level);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

signals:
    void appended(int row);

private:
    QVector<MessageEntry> m_entries;
    int m_nextSequence;
};

}  // namespace studio
}  // namespace arp

#endif
