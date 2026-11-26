#ifndef ARP_STUDIO_STUDIO_I18N_H
#define ARP_STUDIO_STUDIO_I18N_H

#include "arp/studio/export.h"

#include <QObject>
#include <QString>
#include <QTranslator>

class QCoreApplication;
namespace arp {
namespace studio {


/* 中文是源串，不靠 arp3000_zh_CN.qm。
 * 只有切到英文时才加载 arp3000_en_US.qm；文件缺失就留在中文。
 * 选择写在 QSettings 的 ui/language，不写 SQL。
 */
class ARP_STUDIO_CORE_EXPORT StudioI18n : public QObject {
    Q_OBJECT
public:
    static void install(QCoreApplication* app);
    static StudioI18n* instance();

    QString language() const;
    bool setLanguage(const QString& code);

private:
    explicit StudioI18n(QObject* parent = nullptr);

    bool loadCatalog(const QString& code);
    QString normalize(const QString& code) const;

    QTranslator m_translator;
    QString m_language;
};


}  // namespace studio
}  // namespace arp

#endif
