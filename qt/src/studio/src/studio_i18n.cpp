#include "studio_i18n.h"

#include "arp/ui/qt_translation.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QSettings>
#include <QWidget>

namespace arp {
namespace studio {

namespace {

StudioI18n* g_i18n = nullptr;

const char* kLanguageKey = "ui/language";

QStringList catalogDirectories() {
    QStringList dirs;
    const QString appDir = QCoreApplication::applicationDirPath();
    dirs << QDir(appDir).filePath(QLatin1String("i18n"));
    dirs << appDir;
    QStringList starts;
    starts << QDir::currentPath() << appDir;
    for (int s = 0; s < starts.size(); ++s) {
        QDir dir(starts.at(s));
        for (int i = 0; i < 8; ++i) {
            const QString candidate = dir.filePath(QLatin1String("qt/i18n"));
            if (QFile::exists(QDir(candidate).filePath(QLatin1String("arp3000_zh_CN.qm")))
                || QFile::exists(QDir(candidate).filePath(QLatin1String("arp3000_en_US.qm")))) {
                dirs << candidate;
            }
            if (!dir.cdUp()) {
                break;
            }
        }
    }
    return dirs;
}

void notifyLanguageChange() {
    const QWidgetList tops = QApplication::topLevelWidgets();
    for (int i = 0; i < tops.size(); ++i) {
        QEvent event(QEvent::LanguageChange);
        QApplication::sendEvent(tops.at(i), &event);
    }
}

}  // namespace

void StudioI18n::install(QCoreApplication* app) {
    if (g_i18n != nullptr || app == nullptr) {
        return;
    }
    g_i18n = new StudioI18n(app);
    QSettings settings;
    const QString stored = settings.value(QLatin1String(kLanguageKey), QLatin1String("zh_CN")).toString();
    g_i18n->setLanguage(stored);
}

StudioI18n* StudioI18n::instance() {
    return g_i18n;
}

StudioI18n::StudioI18n(QObject* parent)
    : QObject(parent),
      m_language(QLatin1String("zh_CN")) {
}

QString StudioI18n::language() const {
    return m_language;
}

QString StudioI18n::normalize(const QString& code) const {
    if (code == QLatin1String("en_US")) {
        return QLatin1String("en_US");
    }
    return QLatin1String("zh_CN");
}

bool StudioI18n::loadCatalog(const QString& code) {
    const QString base = QLatin1String("arp3000_") + code;
    const QStringList dirs = catalogDirectories();
    for (int i = 0; i < dirs.size(); ++i) {
        if (m_translator.load(base, dirs.at(i))) {
            return true;
        }
    }
    return false;
}

bool StudioI18n::setLanguage(const QString& code) {
    const QString normalized = normalize(code);
    QCoreApplication* app = QCoreApplication::instance();
    if (app != nullptr) {
        app->removeTranslator(&m_translator);
    }
    /* 中文源串自己就能显示。不加载 zh_CN 目录，避免缺文件或旧译文改掉界面。 */
    bool english = false;
    if (normalized == QLatin1String("en_US")) {
        english = loadCatalog(normalized);
    }
    m_language = english ? QString::fromLatin1("en_US") : QString::fromLatin1("zh_CN");
    QSettings settings;
    settings.setValue(QLatin1String(kLanguageKey), m_language);
    settings.sync();
    // Qt 自带对话框（选颜色、选文件、确定取消）跟着界面语言：中文装 Qt 的中文译文，英文卸下。
    if (english) {
        arp::ui::QtTranslation::remove(app);
    } else {
        arp::ui::QtTranslation::install(app);
    }
    if (english && app != nullptr) {
        app->installTranslator(&m_translator);
    } else {
        notifyLanguageChange();
    }
    return normalized == QLatin1String("zh_CN") || english;
}

}  // namespace studio
}  // namespace arp

