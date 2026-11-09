#ifndef ARP_CANVAS_CANVAS_DB_SESSION_H
#define ARP_CANVAS_CANVAS_DB_SESSION_H

// 与 qt/src/operate/db 的 ArpDb 用法对齐：exec / query / open，口令不进模块。

#include "picture_records.h"
#include "signal_point_records.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace canvas {

typedef int (*CanvasDbRowCallback)(
    void *userData,
    int columnCount,
    const char *const *columnNames,
    const char *const *values);

class ICanvasDbSession {
public:
    virtual ~ICanvasDbSession();

    virtual bool isOpen() const = 0;
    virtual bool exec(const QString &sql, QString *errorMessage) = 0;
    virtual bool query(const QString &sql,
                       CanvasDbRowCallback callback,
                       void *userData,
                       QString *errorMessage) = 0;
};

// 内存假库：可打开示例画面与点表，记录经版本通道的 SQL。
class MockCanvasDbSession : public ICanvasDbSession {
public:
  MockCanvasDbSession();

    bool open(QString *errorMessage);
    void close();

    bool isOpen() const override;
    bool exec(const QString &sql, QString *errorMessage) override;
    bool query(const QString &sql,
               CanvasDbRowCallback callback,
               void *userData,
               QString *errorMessage) override;

    const QStringList &executedSql() const { return executedSql_; }

    void seedDefaults();

private:
    bool opened_;
    QStringList executedSql_;
    PicFileInfo picSeed_;
    QList<RtAnalogRow> analogRows_;
    QList<RtDigitalRow> digitalRows_;
};

} // namespace canvas
} // namespace arp

#endif
