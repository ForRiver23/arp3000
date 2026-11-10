#ifndef ARP_STUDIO_I18N_H
#define ARP_STUDIO_I18N_H

#include <QObject>
#include <QString>
#include <QTranslator>

class QCoreApplication;

/* Loads qt/i18n/arp3000_<locale>.qm. Default locale is zh_CN.
 * The choice is stored in QSettings (ui/language), not in SQL.
 */
class StudioI18n : public QObject {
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

#endif
