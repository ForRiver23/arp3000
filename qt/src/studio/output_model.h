#ifndef ARP_STUDIO_OUTPUT_MODEL_H
#define ARP_STUDIO_OUTPUT_MODEL_H

#include <QAbstractTableModel>
#include <QDateTime>
#include <QString>
#include <QVector>

namespace arp {
namespace studio {

/* 信息输出的级别（docs/ui/studio-frame.md 第 2 节）：提示、警告、错误，只给级别那一列上色。 */
enum class OutputLevel {
    Info,
    Warning,
    Error
};

struct OutputEntry {
    int serial;
    QDateTime time;
    OutputLevel level;
    QString module;
    QString text;
    int page;  // 双击时打开的页（StudioPage），-1 表示没有出处
};

/* 组态工具底部「信息输出」的五列：序号、时间、级别、模块、信息内容。只在内存里，不写库，不写设置。 */
class OutputModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column {
        ColumnSerial = 0,
        ColumnTime = 1,
        ColumnLevel = 2,
        ColumnModule = 3,
        ColumnText = 4,
        kColumnCount = 5
    };

    explicit OutputModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    void append(OutputLevel level, const QString& module, const QString& text, int page = -1);
    void clear();
    const OutputEntry& entryAt(int row) const;
    static QString levelText(OutputLevel level);

private:
    QVector<OutputEntry> m_entries;
    int m_nextSerial;
};

}  // namespace studio
}  // namespace arp

#endif
