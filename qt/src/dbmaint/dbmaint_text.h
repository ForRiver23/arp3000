#ifndef ARP_DBMAINT_TEXT_H
#define ARP_DBMAINT_TEXT_H

#include <QObject>
#include <QString>

namespace arp {
namespace dbmaint {

/* 源串就是中文。没有安装翻译文件时，QObject::tr 原样返回这段文字。 */
inline QString trLine(const char *source)
{
    return QObject::tr(source);
}

} // namespace dbmaint
} // namespace arp

#endif
