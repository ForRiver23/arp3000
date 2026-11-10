#ifndef ARP_STUDIO_STUDIO_STORE_H
#define ARP_STUDIO_STUDIO_STORE_H

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace db {
class Database;
}
}  // namespace arp

namespace arp {
namespace studio {

typedef QVector<QString> RecordRow;

/*
 * 数据库组态用的表缓存。表和列来自 schema.h（即 oracle_structure.sql）。
 * 接库后先写库、写成功才改缓存；没有接库时只改缓存（自检和截图用合成数据）。
 * 所有写库语句都用绑定参数。BLOB 列和 CFGSYSUSER.PASSWORD 只读，更新时不写回，
 * 免得经 QString 往返改坏二进制内容或口令。
 */
class StudioStore : public QObject {
    Q_OBJECT
public:
    explicit StudioStore(QObject *parent = nullptr);
    ~StudioStore() override;

    /* 接到已经打开的库（不转让所有权）并读回各表。失败时缓存保持原样。 */
    bool attach(arp::db::Database *database, QString *error);
    /* 自己按 ini 打开一个连接（自检用）。口令只从 ini 的 password_env 指的环境变量读。 */
    bool connectDb(const QString &iniPath, QString *error);
    void detach();
    bool dbBacked() const;
    arp::db::Database *database() const;
    /* 从库里重读全部表；没有接库时什么也不做并返回 true。 */
    bool reload(QString *error);

    int columnIndex(const QString &table, const QString &column) const;
    int rowCount(const QString &table) const;
    QString cell(const QString &table, int row, int column) const;
    QString cell(const QString &table, int row, const QString &column) const;
    RecordRow row(const QString &table, int index) const;
    /* 第一行 column 等于 value 的行号（数字按值比较），没有返回 -1。 */
    int findRow(const QString &table, const QString &column, const QString &value) const;
    QString primaryKeyOf(const QString &table, int row) const;

    RecordRow blankRow(const QString &table) const;
    /* 主键取现有最大值加一；extra 里的值也算已占用。 */
    QString suggestId(const QString &table, const QStringList &extra = QStringList()) const;
    /* 按字段规则校验并规范化一行。editingRow 是正在修改的行（-1 表示新增），主键查重时跳过它。 */
    bool validate(const QString &table, const RecordRow &input, int editingRow,
                  RecordRow *normalized, QString *error) const;

    bool insertRow(const QString &table, const RecordRow &input, QString *error);
    bool updateRow(const QString &table, int index, const RecordRow &input, QString *error);
    /* 只改给出的列，其余列不写库。 */
    bool updateCells(const QString &table, int index, const QHash<QString, QString> &values,
                     QString *error);
    bool removeRow(const QString &table, int index, QString *error);
    bool canRemove(const QString &table, int index, QString *error) const;

    /* 合成数据直接进缓存（接库时也写库），只做列数和数字检查。 */
    bool appendFixture(const QString &table, const RecordRow &input, QString *error);
    void setFixtureModelPoints(const QString &modelName, const QVector<RecordRow> &rows);

    /* 读一个二次设备模板的点表：表名就是模板名。没有接库时读合成数据。 */
    bool loadModelPoints(const QString &modelName, QVector<RecordRow> *rows,
                         QString *error) const;
    /* 整表替换一个模板的点表。接库时这张表必须已经在库里：按规定不建表，没有就报错。 */
    bool saveModelPoints(const QString &modelName, const QVector<RecordRow> &rows, QString *error);

    /* 一次批量修改结束后通知一次，避免每行都刷新界面。 */
    void beginBatch();
    void endBatch();

signals:
    void changed();

private:
    StudioStore(const StudioStore &) = delete;
    StudioStore &operator=(const StudioStore &) = delete;

    bool hasReference(const QString &table, const QString &column, const QString &id) const;
    void notifyChanged();
    bool loadTables(QHash<QString, QVector<RecordRow> > *loaded, QString *error) const;
    bool dbInsert(const QString &table, const RecordRow &values, QString *error);
    bool dbUpdate(const QString &table, const QString &oldId, const RecordRow &values,
                  const QStringList &columns, QString *error);
    bool dbDelete(const QString &table, const QString &id, QString *error);

    QHash<QString, QVector<RecordRow> > m_rows;
    QHash<QString, QVector<RecordRow> > m_fixturePoints;
    arp::db::Database *m_database;
    arp::db::Database *m_ownedDatabase;
    int m_batchDepth;
    bool m_batchDirty;
};

/* 两个主键值是否相同：都是整数时按值比较（"007" 等于 "7"），否则按去空白后的文本比较。 */
bool sameKey(const QString &left, const QString &right);

}  // namespace studio
}  // namespace arp

#endif
