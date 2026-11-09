#include "self_check.h"

#include "access_policy.h"
#include "field_rules.h"
#include "node_page.h"
#include "record_dialog.h"
#include "record_model.h"
#include "schema.h"
#include "store.h"
#include "studio_i18n.h"
#include "studio_style.h"
#include "studio_window.h"
#include "table_page.h"
#include "studio_ui.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTreeWidget>

#include <cstdio>

namespace {

int fail(const QString& text) {
    std::fprintf(stderr, "SELF_CHECK_FAIL %s\n", text.toUtf8().constData());
    return 1;
}

bool containsIpv4(const QString& text) {
    for (int start = 0; start < text.size(); ++start) {
        if (!text.at(start).isDigit()) {
            continue;
        }
        int cursor = start;
        int parts = 0;
        bool matched = true;
        while (parts < 4) {
            if (cursor >= text.size() || !text.at(cursor).isDigit()) {
                matched = false;
                break;
            }
            const int begin = cursor;
            while (cursor < text.size() && text.at(cursor).isDigit()) {
                cursor += 1;
            }
            if (cursor - begin > 3) {
                matched = false;
                break;
            }
            parts += 1;
            if (parts < 4) {
                if (cursor >= text.size() || text.at(cursor) != QLatin1Char('.')) {
                    matched = false;
                    break;
                }
                cursor += 1;
            }
        }
        if (matched && parts == 4) {
            return true;
        }
    }
    return false;
}

QStringList splitSqlColumns(const QString& body) {
    QStringList parts;
    QString buffer;
    int depth = 0;
    bool quote = false;
    for (int i = 0; i < body.size(); ++i) {
        const QChar ch = body.at(i);
        if (ch == QLatin1Char('"')) {
            quote = !quote;
            buffer += ch;
            continue;
        }
        if (!quote && ch == QLatin1Char('(')) {
            depth += 1;
        } else if (!quote && ch == QLatin1Char(')')) {
            depth -= 1;
        }
        if (ch == QLatin1Char(',') && depth == 0 && !quote) {
            parts.append(buffer.trimmed());
            buffer.clear();
        } else {
            buffer += ch;
        }
    }
    if (!buffer.trimmed().isEmpty()) {
        parts.append(buffer.trimmed());
    }
    return parts;
}

QString compareSqlFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return StudioUi::tr("Cannot read the column definition");
    }
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    QHash<QString, QStringList> names;
    QHash<QString, QStringList> types;
    QHash<QString, QList<bool> > required;
    QHash<QString, QString> defaults;
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (line.startsWith(QLatin1String("CREATE TABLE \""))) {
            const int quote = line.indexOf(QLatin1Char('"'), 13);
            const int nameEnd = line.indexOf(QLatin1Char('"'), quote + 1);
            const int bodyBegin = line.indexOf(QLatin1Char('('), nameEnd);
            const int bodyEnd = line.lastIndexOf(QLatin1Char(')'));
            if (quote < 0 || nameEnd < 0 || bodyBegin < 0 || bodyEnd < bodyBegin) {
                continue;
            }
            const QString table = line.mid(quote + 1, nameEnd - quote - 1);
            const QStringList columns = splitSqlColumns(line.mid(bodyBegin + 1, bodyEnd - bodyBegin - 1));
            for (int c = 0; c < columns.size(); ++c) {
                const QString part = columns.at(c);
                if (!part.startsWith(QLatin1Char('"'))) {
                    return StudioUi::tr("The column definition cannot be parsed");
                }
                const int end = part.indexOf(QLatin1Char('"'), 1);
                const QString name = part.mid(1, end - 1);
                QString type = part.mid(end + 1).trimmed();
                bool notNull = false;
                if (type.endsWith(QLatin1String("NOT NULL"))) {
                    notNull = true;
                    type = type.left(type.size() - 8).trimmed();
                }
                names[table].append(name);
                types[table].append(type);
                required[table].append(notNull);
            }
        }
        if (line.startsWith(QLatin1String("ALTER TABLE \"")) && line.contains(QLatin1String(" DEFAULT "))) {
            const int tableQuote = line.indexOf(QLatin1Char('"'));
            const int tableEnd = line.indexOf(QLatin1Char('"'), tableQuote + 1);
            const int colQuote = line.indexOf(QLatin1Char('"'), tableEnd + 1);
            const int colEnd = line.indexOf(QLatin1Char('"'), colQuote + 1);
            const int marker = line.indexOf(QLatin1String("DEFAULT "));
            if (tableQuote < 0 || colEnd < 0 || marker < 0) {
                continue;
            }
            const QString table = line.mid(tableQuote + 1, tableEnd - tableQuote - 1);
            const QString column = line.mid(colQuote + 1, colEnd - colQuote - 1);
            QString value = line.mid(marker + 8).trimmed();
            if (value.endsWith(QLatin1Char(')'))) {
                value.chop(1);
                value = value.trimmed();
            }
            defaults.insert(table + QLatin1Char('.') + column, value);
        }
    }
    const QVector<TableDef>& tables = studioTables();
    for (int t = 0; t < tables.size(); ++t) {
        const TableDef& table = tables.at(t);
        if (!names.contains(table.name)) {
            return StudioUi::tr("Schema file is missing table ") + table.name;
        }
        if (names.value(table.name).size() != table.columns.size()) {
            return table.name + StudioUi::tr(" column count differs");
        }
        for (int c = 0; c < table.columns.size(); ++c) {
            const ColumnDef& column = table.columns.at(c);
            if (names.value(table.name).at(c) != column.name
                || types.value(table.name).at(c) != column.sqlType
                || required.value(table.name).at(c) != column.notNull) {
                return table.name + QLatin1Char('.') + column.name + StudioUi::tr(" does not match the schema file");
            }
            const QString key = table.name + QLatin1Char('.') + column.name;
            if (defaults.contains(key)) {
                if (!column.hasDefault || column.defaultValue != defaults.value(key)) {
                    return key + StudioUi::tr(" default does not match");
                }
            } else if (column.hasDefault) {
                return key + StudioUi::tr(" has an extra default");
            }
        }
    }
    return QString();
}

QString findSql() {
    QStringList starts;
    starts << QDir::currentPath() << QCoreApplication::applicationDirPath();
    for (int s = 0; s < starts.size(); ++s) {
        QDir dir(starts.at(s));
        for (int i = 0; i < 8; ++i) {
            const QString candidate = dir.filePath(QString::fromLatin1("db/ghlxagc-scada/source/oracle_structure.sql"));
            if (QFile::exists(candidate)) {
                return candidate;
            }
            if (!dir.cdUp()) {
                break;
            }
        }
    }
    return QString();
}

bool storeHasSecret(StudioStore* store, const QString& secret) {
    const QVector<TableDef>& tables = studioTables();
    for (int t = 0; t < tables.size(); ++t) {
        const QString table = tables.at(t).name;
        const int rows = store->rowCount(table);
        const int columns = tables.at(t).columns.size();
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < columns; ++column) {
                if (store->cell(table, row, column).contains(secret)) {
                    return true;
                }
            }
        }
    }
    const QVector<MessageRecord>& messages = store->messages();
    for (int i = 0; i < messages.size(); ++i) {
        const MessageRecord& message = messages.at(i);
        if (message.timeText.contains(secret) || message.direction.contains(secret)
            || message.moduleName.contains(secret) || message.netName.contains(secret)
            || message.category.contains(secret) || message.hexText.contains(secret)) {
            return true;
        }
    }
    return false;
}

int columnOf(RecordModel* model, const QString& name) {
    for (int section = 0; section < model->columnCount(); ++section) {
        if (model->headerData(section, Qt::Horizontal, Qt::DisplayRole).toString() == name) {
            return section;
        }
    }
    return -1;
}

int countTree(QTreeWidgetItem* item) {
    if (item == nullptr) {
        return 0;
    }
    int total = 1;
    for (int i = 0; i < item->childCount(); ++i) {
        total += countTree(item->child(i));
    }
    return total;
}

int countTree(QTreeWidget* tree) {
    int total = 0;
    if (tree == nullptr) {
        return 0;
    }
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        total += countTree(tree->topLevelItem(i));
    }
    return total;
}

bool navShown(QWidget* window, const char* name) {
    QWidget* widget = window->findChild<QWidget*>(QString::fromLatin1(name));
    return widget != nullptr && widget->isVisible();
}

bool actionShown(QWidget* window, const char* name) {
    QAction* action = window->findChild<QAction*>(QString::fromLatin1(name));
    return action != nullptr && action->isVisible();
}

bool buttonEnabled(QWidget* window, const char* name) {
    QPushButton* button = window->findChild<QPushButton*>(QString::fromLatin1(name));
    return button != nullptr && button->isEnabled();
}

QString grantLine(int page, const QString& state) {
    return studioPageTitle(page) + StudioUi::tr(":") + state;
}

bool summaryHas(QWidget* window, const QString& line) {
    QLabel* summary = window->findChild<QLabel*>(QString::fromLatin1("access.summary"));
    return summary != nullptr && summary->text().contains(line);
}

QString checkMenus(StudioWindow* window) {
    QString error;
    if (window->loginWith(StudioUi::tr("Missing person"), QString(), &error)) {
        return StudioUi::tr("An unknown user was able to log in");
    }
    if (window->loginWith(StudioUi::tr("Maintainer"), QLatin1String("x"), &error)) {
        return StudioUi::tr("A user without a password accepted input");
    }
    if (!window->loginWith(StudioUi::tr("Maintainer"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    QPushButton* loginButton = window->findChild<QPushButton*>(QString::fromLatin1("session.login"));
    if (loginButton == nullptr) {
        return StudioUi::tr("Missing log in");
    }
    loginButton->click();
    QApplication::processEvents();
    QLineEdit* password = window->findChild<QLineEdit*>(QString::fromLatin1("login.password"));
    QLabel* state = window->findChild<QLabel*>(QString::fromLatin1("login.state"));
    if (password == nullptr || state == nullptr || !password->text().isEmpty()
        || password->echoMode() != QLineEdit::Password || state->text() != StudioUi::tr("Not set")) {
        return StudioUi::tr("The login box echoed the password");
    }
    QDialog* dialog = window->findChild<QDialog*>(QString::fromLatin1("login.dialog"));
    if (dialog != nullptr) {
        dialog->hide();
    }
    const char* navNames[] = {
        "nav.primary", "nav.points", "nav.ports", "nav.nodes",
        "nav.messages", "nav.users", "nav.access", "nav.database",
        "nav.dbmaint", "nav.realtime"
    };
    for (int i = 0; i < kStudioPageCount; ++i) {
        if (!navShown(window, navNames[i])) {
            return StudioUi::tr("The maintainer cannot see every menu");
        }
    }
    if (!summaryHas(window, grantLine(PagePrimary, StudioUi::tr("Visible, editable")))
        || !summaryHas(window, grantLine(PageMessages, StudioUi::tr("Visible, read-only")))
        || !summaryHas(window, grantLine(PageAccess, StudioUi::tr("Visible, read-only")))
        || !summaryHas(window, grantLine(PageRealtime, StudioUi::tr("Visible, editable")))) {
        return StudioUi::tr("The maintainer menu result is wrong");
    }
    QLabel* gap = window->findChild<QLabel*>(QString::fromLatin1("access.gap"));
    if (gap == nullptr
        || gap->text() != StudioUi::tr("Object-level permissions are not implemented: rows are not filtered by substation, bay, equipment, or point. Monitor and interlock bits only switch pages.")) {
        return StudioUi::tr("The object-level permission gap is missing");
    }
    QTreeWidget* tree = window->findChild<QTreeWidget*>(QString::fromLatin1("tree.assets"));
    const int treeCount = countTree(tree);
    if (!window->loginWith(StudioUi::tr("Monitor"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    if (tree == nullptr || countTree(tree) != treeCount
        || tree->findItems(QString::fromLatin1("SITEID=1"), Qt::MatchContains | Qt::MatchRecursive).isEmpty()) {
        return StudioUi::tr("Menu isolation filtered the substation tree by object");
    }
    if (navShown(window, "nav.primary") || navShown(window, "nav.users")
        || navShown(window, "nav.database") || navShown(window, "nav.dbmaint")
        || navShown(window, "nav.ports")
        || actionShown(window, "menu.users")) {
        return StudioUi::tr("The monitor user can see a menu that should be hidden");
    }
    if (!navShown(window, "nav.points") || !navShown(window, "nav.messages")
        || !navShown(window, "nav.access") || !navShown(window, "nav.realtime")) {
        return StudioUi::tr("The monitor user is missing a monitor menu");
    }
    QWidget* monitorDatabase = window->findChild<QWidget*>(QString::fromLatin1("page.database"));
    QWidget* monitorDbMaint = window->findChild<QWidget*>(QString::fromLatin1("page.dbmaint"));
    if (buttonEnabled(window, "add.RTANALOG") || buttonEnabled(window, "node.swap")
        || (monitorDatabase != nullptr && monitorDatabase->isEnabled())
        || (monitorDbMaint != nullptr && monitorDbMaint->isEnabled())) {
        return StudioUi::tr("A read-only user can still edit");
    }
    if (!summaryHas(window, grantLine(PagePoints, StudioUi::tr("Visible, read-only")))
        || !summaryHas(window, grantLine(PageRealtime, StudioUi::tr("Visible, read-only")))
        || !summaryHas(window, grantLine(PagePrimary, StudioUi::tr("Hidden")))) {
        return StudioUi::tr("The monitor menu result is wrong");
    }
    if (!window->loginWith(StudioUi::tr("Standard"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    QWidget* standardPorts = window->findChild<QWidget*>(QString::fromLatin1("page.ports"));
    if (!navShown(window, "nav.ports") || !navShown(window, "nav.access")
        || navShown(window, "nav.primary") || navShown(window, "nav.points")
        || navShown(window, "nav.messages") || navShown(window, "nav.users")
        || navShown(window, "nav.nodes") || navShown(window, "nav.database")
        || navShown(window, "nav.dbmaint") || navShown(window, "nav.realtime")) {
        return StudioUi::tr("The standard group did not isolate menus from STDUSERGROUPAUTHORITY");
    }
    if (standardPorts == nullptr || !standardPorts->isEnabled()) {
        return StudioUi::tr("The standard group cannot maintain ports");
    }
    if (!summaryHas(window, grantLine(PagePorts, StudioUi::tr("Visible, editable")))
        || !summaryHas(window, grantLine(PageDbMaint, StudioUi::tr("Hidden")))
        || !summaryHas(window, grantLine(PageRealtime, StudioUi::tr("Hidden")))) {
        return StudioUi::tr("The standard group menu result is wrong");
    }
    if (!window->loginWith(StudioUi::tr("Maintainer"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    if (!buttonEnabled(window, "add.RTANALOG") || !buttonEnabled(window, "node.swap")) {
        return StudioUi::tr("The maintainer cannot edit");
    }
    return QString();
}

bool insideMountedPage(QWidget* widget) {
    const char* names[] = {
        "page.messages", "page.ports", "page.database", "page.dbmaint", "page.realtime"
    };
    QWidget* cursor = widget == nullptr ? nullptr : widget->parentWidget();
    while (cursor != nullptr) {
        const QString name = cursor->objectName();
        for (int i = 0; i < 5; ++i) {
            if (name == QString::fromLatin1(names[i])) {
                return true;
            }
        }
        cursor = cursor->parentWidget();
    }
    return false;
}

}  // namespace

int runStudioSelfCheck(const QString& snapDir) {
    if (StudioI18n::instance() != nullptr) {
        StudioI18n::instance()->setLanguage(QLatin1String("zh_CN"));
    }
    StudioWindow window;
    StudioStore* store = window.store();
    if (store->rowCount(QLatin1String("CFGSITE")) < 1) {
        return fail(StudioUi::tr("Sample data did not open"));
    }
    const QVector<TableDef>& tables = studioTables();
    for (int t = 0; t < tables.size(); ++t) {
        if (tables.at(t).name == QLatin1String("ALARMSCHEME")) {
            return fail(StudioUi::tr("ALARMSCHEME should not be read"));
        }
        const int rows = store->rowCount(tables.at(t).name);
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < tables.at(t).columns.size(); ++column) {
                const QString value = store->cell(tables.at(t).name, row, column);
                if (containsIpv4(value)) {
                    return fail(tables.at(t).name + StudioUi::tr(" contains an address"));
                }
            }
        }
    }
    if (!store->cell(QLatin1String("CFGSITE"), 0, QLatin1String("SITENAME")).isEmpty()
        || !store->cell(QLatin1String("CFGSITE"), 0, QLatin1String("GDJNAME")).isEmpty()) {
        return fail(StudioUi::tr("The sample contains a substation name"));
    }
    if (!store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PASSWORD")).isEmpty()
        || store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PERSONNAME")) != StudioUi::tr("Maintainer")) {
        return fail(StudioUi::tr("The sample contains a password"));
    }
    bool foundStandard = false;
    const int standardRows = store->rowCount(QLatin1String("STDUSERGROUPAUTHORITY"));
    for (int row = 0; row < standardRows; ++row) {
        if (store->cell(QLatin1String("STDUSERGROUPAUTHORITY"), row, QLatin1String("USERGROUPID")) == QLatin1String("3")
            && store->cell(QLatin1String("STDUSERGROUPAUTHORITY"), row, QLatin1String("GROUPAUTHORITY")) == QLatin1String("4")
            && store->cell(QLatin1String("STDUSERGROUPAUTHORITY"), row, QLatin1String("USERGROUPNAME")) == StudioUi::tr("Standard")) {
            foundStandard = true;
        }
    }
    if (!foundStandard) {
        return fail(StudioUi::tr("Standard group authority did not use the existing columns"));
    }
    if (!store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP1")).isEmpty()
        || !store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP2")).isEmpty()
        || !store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP3")).isEmpty()) {
        return fail(StudioUi::tr("The sample contains a node address"));
    }

    const QString sql = findSql();
    if (!sql.isEmpty()) {
        const QString mismatch = compareSqlFile(sql);
        if (!mismatch.isEmpty()) {
            return fail(mismatch);
        }
        std::fprintf(stdout, "SELF_CHECK_SQL %s\n", sql.toUtf8().constData());
    }

    window.show();
    QApplication::processEvents();

    if (QApplication::style() == nullptr) {
        return fail(StudioUi::tr("The interface style is missing"));
    }
    const QString styleClass = QString::fromLatin1(QApplication::style()->metaObject()->className());
    const bool fusionBase = styleClass.contains(QLatin1String("Fusion"));
    const bool styleSheetOverFusion = StudioStyle::fusionApplied()
        && styleClass.contains(QLatin1String("StyleSheet"));
    if (!fusionBase && !styleSheetOverFusion) {
        return fail(StudioUi::tr("Fusion is not in use"));
    }
    if (QApplication::font().pointSize() != StudioStyle::pointSize()
        || QApplication::font().family() != StudioStyle::fontFamily()) {
        return fail(StudioUi::tr("Font or point size is not uniform"));
    }
    if (!qApp->styleSheet().contains(StudioStyle::background(StudioTone::Alarm).name())
        || !qApp->styleSheet().contains(StudioStyle::background(StudioTone::Normal).name())
        || !qApp->styleSheet().contains(StudioStyle::background(StudioTone::Maintenance).name())) {
        return fail(StudioUi::tr("The stylesheet is missing a status color"));
    }

    QStackedWidget* stack = window.findChild<QStackedWidget*>(QString::fromLatin1("pages.stack"));
    if (stack == nullptr || stack->count() != kStudioPageCount) {
        return fail(StudioUi::tr("The page count is wrong"));
    }
    if (!window.findChildren<QTableWidget*>().isEmpty()) {
        return fail(StudioUi::tr("Large tables must not use QTableWidget"));
    }
    if (window.findChildren<QTableView*>().isEmpty()) {
        return fail(StudioUi::tr("QTableView is missing"));
    }

    TablePage* sites = window.findChild<TablePage*>(QString::fromLatin1("page.CFGSITE"));
    TablePage* analogs = window.findChild<TablePage*>(QString::fromLatin1("page.RTANALOG"));
    TablePage* digitals = window.findChild<TablePage*>(QString::fromLatin1("page.RTDIGITAL"));
    TablePage* users = window.findChild<TablePage*>(QString::fromLatin1("page.CFGSYSUSER"));
    TablePage* equips = window.findChild<TablePage*>(QString::fromLatin1("page.CFGEQUIP"));
    NodePage* nodes = window.findChild<NodePage*>(QString::fromLatin1("page.nodes"));
    QWidget* messages = window.findChild<QWidget*>(QString::fromLatin1("page.messages"));
    QWidget* ports = window.findChild<QWidget*>(QString::fromLatin1("page.ports"));
    QWidget* database = window.findChild<QWidget*>(QString::fromLatin1("page.database"));
    QWidget* dbmaint = window.findChild<QWidget*>(QString::fromLatin1("page.dbmaint"));
    QWidget* realtime = window.findChild<QWidget*>(QString::fromLatin1("page.realtime"));
    QPushButton* dbmaintNav = window.findChild<QPushButton*>(QString::fromLatin1("nav.dbmaint"));
    QPushButton* realtimeNav = window.findChild<QPushButton*>(QString::fromLatin1("nav.realtime"));
    if (sites == nullptr || analogs == nullptr || digitals == nullptr || users == nullptr
        || equips == nullptr || nodes == nullptr || messages == nullptr || ports == nullptr
        || database == nullptr || dbmaint == nullptr || dbmaintNav == nullptr
        || realtime == nullptr || realtimeNav == nullptr) {
        return fail(StudioUi::tr("The pages are not fully assembled"));
    }
    if (window.findChild<TablePage*>(QString::fromLatin1("page.CFGCOMMPORT")) != nullptr) {
        return fail(StudioUi::tr("The port editor is incomplete"));
    }
    QString dbmaintLabel;
    dbmaintLabel += QChar(0x6570);
    dbmaintLabel += QChar(0x636E);
    dbmaintLabel += QChar(0x5E93);
    dbmaintLabel += QChar(0x7EF4);
    dbmaintLabel += QChar(0x62A4);
    if (dbmaintNav->text() != dbmaintLabel || dbmaintNav->text() != StudioUi::tr("Database maintenance")) {
        return fail(StudioUi::tr("Chinese label for database maintenance is missing"));
    }
    QString realtimeLabel;
    realtimeLabel += QChar(0x5B9E);
    realtimeLabel += QChar(0x65F6);
    realtimeLabel += QChar(0x6570);
    realtimeLabel += QChar(0x636E);
    if (realtimeNav->text() != realtimeLabel || realtimeNav->text() != StudioUi::tr("Realtime data")) {
        return fail(StudioUi::tr("Chinese label for realtime data is missing"));
    }
    if (!realtime->findChildren<QTabWidget*>().isEmpty()
        || !realtime->findChildren<QAbstractButton*>().isEmpty()) {
        return fail(StudioUi::tr("A forbidden action is present"));
    }
    if (sites->model()->columnCount() != findTable(QLatin1String("CFGSITE"))->columns.size()) {
        return fail(StudioUi::tr("CFGSITE column count is wrong"));
    }
    if (sites->model()->headerData(0, Qt::Horizontal, Qt::DisplayRole).toString() != QLatin1String("SITEID")
        || sites->model()->headerData(1, Qt::Horizontal, Qt::DisplayRole).toString() != QLatin1String("SITENAME")) {
        return fail(StudioUi::tr("The field name does not match the column name"));
    }
    if (analogs->model()->columnCount() != 57 || digitals->model()->columnCount() != 66) {
        return fail(StudioUi::tr("Point column count is wrong"));
    }
    if (nodes->model()->columnCount() != 38) {
        return fail(StudioUi::tr("Node column count is wrong"));
    }
    if (columnOf(nodes->model(), QLatin1String("NODEIP1")) >= 0
        || columnOf(nodes->model(), QLatin1String("NODEIP2")) >= 0
        || columnOf(nodes->model(), QLatin1String("NODEIP3")) >= 0) {
        return fail(StudioUi::tr("The node page shows an address column"));
    }
    const int passColumn = columnOf(users->model(), QLatin1String("PASSWORD"));
    if (passColumn < 0
        || users->model()->data(users->model()->index(0, passColumn), Qt::DisplayRole).toString() != StudioUi::tr("Not set")) {
        return fail(StudioUi::tr("PASSWORD is not shown as not set"));
    }
    TablePage* standard = window.findChild<TablePage*>(QString::fromLatin1("page.STDUSERGROUPAUTHORITY"));
    if (standard == nullptr || standard->model()->columnCount() != 3
        || standard->model()->headerData(0, Qt::Horizontal, Qt::DisplayRole).toString() != QLatin1String("USERGROUPID")
        || standard->model()->headerData(1, Qt::Horizontal, Qt::DisplayRole).toString() != QLatin1String("USERGROUPNAME")
        || standard->model()->headerData(2, Qt::Horizontal, Qt::DisplayRole).toString() != QLatin1String("GROUPAUTHORITY")) {
        return fail(StudioUi::tr("The standard authority table is wrong"));
    }
    const QString menuError = checkMenus(&window);
    if (!menuError.isEmpty()) {
        return fail(menuError);
    }

    QLabel* normal = window.findChild<QLabel*>(QString::fromLatin1("legend.normal"));
    QLabel* alarm = window.findChild<QLabel*>(QString::fromLatin1("legend.alarm"));
    QLabel* maintenance = window.findChild<QLabel*>(QString::fromLatin1("legend.maintenance"));
    if (normal == nullptr || alarm == nullptr || maintenance == nullptr) {
        return fail(StudioUi::tr("The normal, alarm, and maintenance legend is missing"));
    }
    if (normal->palette().color(QPalette::Window) != StudioStyle::background(StudioTone::Normal)
        || alarm->palette().color(QPalette::Window) != StudioStyle::background(StudioTone::Alarm)
        || maintenance->palette().color(QPalette::Window) != StudioStyle::background(StudioTone::Maintenance)) {
        return fail(StudioUi::tr("Alarm colors do not match"));
    }

    QTreeWidget* tree = window.findChild<QTreeWidget*>(QString::fromLatin1("tree.assets"));
    if (tree == nullptr) {
        return fail(StudioUi::tr("The substation tree is missing"));
    }
    const QList<QTreeWidgetItem*> siteItems = tree->findItems(
        QString::fromLatin1("SITEID=1"), Qt::MatchContains | Qt::MatchRecursive);
    if (siteItems.isEmpty()) {
        return fail(StudioUi::tr("The tree has no substation"));
    }
    tree->setCurrentItem(siteItems.first());
    QApplication::processEvents();
    const int flagColumn = columnOf(equips->model(), QLatin1String("ABNORMALFLASHFLAG"));
    if (flagColumn < 0 || equips->model()->rowCount() < 2) {
        return fail(StudioUi::tr("The equipment table has no sample"));
    }
    const QColor normalCell = equips->model()->data(
        equips->model()->index(0, flagColumn), Qt::BackgroundRole).value<QColor>();
    const QColor alarmCell = equips->model()->data(
        equips->model()->index(1, flagColumn), Qt::BackgroundRole).value<QColor>();
    if (normalCell != StudioStyle::background(StudioTone::Normal)
        || alarmCell != StudioStyle::background(StudioTone::Alarm)) {
        return fail(StudioUi::tr("Equipment status colors do not match"));
    }

    const QList<QTreeWidgetItem*> unitItems = tree->findItems(
        QString::fromLatin1("UNITID=2"), Qt::MatchContains | Qt::MatchRecursive);
    if (unitItems.isEmpty()) {
        return fail(StudioUi::tr("The tree has no unit"));
    }
    tree->setCurrentItem(unitItems.first());
    QApplication::processEvents();
    if (analogs->model()->rowCount() != 1 || digitals->model()->rowCount() != 0) {
        return fail(StudioUi::tr("Points are not filtered by the current unit"));
    }

    const QString hostBefore = store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("HOSTSLAVEPROP"));
    const QString peerBefore = store->cell(QLatin1String("RTNODEINFO"), 1, QLatin1String("HOSTSLAVEPROP"));
    QPushButton* swap = window.findChild<QPushButton*>(QString::fromLatin1("node.swap"));
    if (swap == nullptr) {
        return fail(StudioUi::tr("Swap host and standby is missing"));
    }
    swap->click();
    QApplication::processEvents();
    if (store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("HOSTSLAVEPROP")) != peerBefore
        || store->cell(QLatin1String("RTNODEINFO"), 1, QLatin1String("HOSTSLAVEPROP")) != hostBefore) {
        return fail(StudioUi::tr("Host and standby roles did not swap"));
    }
    if (containsIpv4(store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP1")))) {
        return fail(StudioUi::tr("Swapping roles wrote an address"));
    }

    {
        const QString secret = QString::fromLatin1("plain-secret");
        RecordDialog dialog(store, QLatin1String("CFGSYSUSER"), store->row(QLatin1String("CFGSYSUSER"), 0), 0, &window);
        QLineEdit* password = dialog.findChild<QLineEdit*>(QString::fromLatin1("edit.PASSWORD"));
        QLineEdit* person = dialog.findChild<QLineEdit*>(QString::fromLatin1("edit.PERSONNAME"));
        if (password == nullptr || person == nullptr || !password->text().isEmpty()
            || password->echoMode() != QLineEdit::Password) {
            return fail(StudioUi::tr("The password editor echoed the original value"));
        }
        person->setText(QString::fromLatin1("1"));
        password->setText(secret);
        QString error;
        if (!dialog.submit(&error)) {
            return fail(error);
        }
        if (!password->text().isEmpty()) {
            return fail(StudioUi::tr("The password is still echoed after save"));
        }
        const QVector<QString> saved = dialog.values();
        for (int i = 0; i < saved.size(); ++i) {
            if (saved.at(i).contains(secret)) {
                return fail(StudioUi::tr("The password was written into the record"));
            }
        }
        if (!users->commitDialog(&dialog, &error)) {
            return fail(error);
        }
        if (store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PASSWORD")) != passwordMark()) {
            return fail(StudioUi::tr("The password mark is wrong"));
        }
        if (users->model()->data(users->model()->index(0, passColumn), Qt::DisplayRole).toString() != StudioUi::tr("Set")) {
            return fail(StudioUi::tr("PASSWORD is not shown as set"));
        }
        if (storeHasSecret(store, secret)) {
            return fail(StudioUi::tr("The password was kept in memory"));
        }
        const QString typed = QString::fromLatin1("typed-once");
        QString loginError;
        if (window.loginWith(QLatin1String("1"), QString(), &loginError)) {
            return fail(StudioUi::tr("An empty password was accepted for a user marked set"));
        }
        if (!window.loginWith(QLatin1String("1"), typed, &loginError)) {
            return fail(loginError);
        }
        if (storeHasSecret(store, typed)
            || store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PASSWORD")) != passwordMark()) {
            return fail(StudioUi::tr("The login input was written into the record"));
        }
    }

    const QList<QLineEdit*> dbEdits = database->findChildren<QLineEdit*>();
    for (int i = 0; i < dbEdits.size(); ++i) {
        if (dbEdits.at(i)->echoMode() == QLineEdit::Password) {
            return fail(StudioUi::tr("The database mount accepts a password"));
        }
    }
    if (!dbmaint->findChildren<QAbstractButton*>().isEmpty()) {
        return fail(StudioUi::tr("A forbidden action is present"));
    }

    const QList<QAbstractButton*> buttons = window.findChildren<QAbstractButton*>();
    for (int i = 0; i < buttons.size(); ++i) {
        const QString text = buttons.at(i)->text();
        if (text.contains(StudioUi::tr("Send")) || text.contains(StudioUi::tr("Compose")) || text.contains(StudioUi::tr("Assemble frame"))
            || text.contains(StudioUi::tr("Dispatch")) || text == StudioUi::tr("Runtime display")
            || text.contains(StudioUi::tr("Save configuration")) || text.contains(StudioUi::tr("Synchronize databases"))
            || text.contains(StudioUi::tr("Import")) || text.contains(StudioUi::tr("Export"))
            || text.contains(StudioUi::tr("Upgrade")) || text.contains(StudioUi::tr("Backup"))
            || text.contains(StudioUi::tr("Clean up"))) {
            return fail(StudioUi::tr("A forbidden action is present"));
        }
    }
    const QList<QAction*> actions = window.findChildren<QAction*>();
    for (int i = 0; i < actions.size(); ++i) {
        const QString text = actions.at(i)->text();
        if (text.contains(StudioUi::tr("Send")) || text.contains(StudioUi::tr("Compose")) || text == StudioUi::tr("Runtime display")
            || text.contains(StudioUi::tr("Save configuration")) || text.contains(StudioUi::tr("Synchronize databases"))
            || text.contains(StudioUi::tr("Import")) || text.contains(StudioUi::tr("Export"))
            || text.contains(StudioUi::tr("Upgrade")) || text.contains(StudioUi::tr("Backup"))
            || text.contains(StudioUi::tr("Clean up"))) {
            return fail(StudioUi::tr("A forbidden action is present in a menu"));
        }
    }
    const QList<QWidget*> widgets = window.findChildren<QWidget*>();
    for (int i = 0; i < widgets.size(); ++i) {
        if (insideMountedPage(widgets.at(i))) {
            continue;
        }
        if (!widgets.at(i)->styleSheet().isEmpty()) {
            return fail(StudioUi::tr("A stylesheet is set on a widget"));
        }
    }
    QSplitter* split = window.findChild<QSplitter*>(QString::fromLatin1("split.main"));
    if (split == nullptr || split->sizes().size() != 2 || split->sizes().at(0) >= split->sizes().at(1)) {
        return fail(StudioUi::tr("The splitter ratio is wrong"));
    }
    if (!store->dataSourceText().contains(StudioUi::tr("memory"))) {
        return fail(StudioUi::tr("The in-memory sample is not labeled"));
    }
    QLabel* boundary = window.findChild<QLabel*>(QString::fromLatin1("boundary.client"));
    if (boundary == nullptr || boundary->text() != StudioUi::tr("Runtime displays are outside this module")
        || boundary->text() == QLatin1String("Runtime displays are outside this module")) {
        return fail(StudioUi::tr("zh_CN catalog did not translate the boundary"));
    }
    if (StudioI18n::instance() == nullptr
        || !StudioI18n::instance()->setLanguage(QLatin1String("en_US"))) {
        return fail(StudioUi::tr("en_US did not restore the English boundary"));
    }
    QApplication::processEvents();
    if (boundary->text() != QLatin1String("Runtime displays are outside this module")) {
        return fail(StudioUi::tr("en_US did not restore the English boundary"));
    }
    QSettings settings;
    if (settings.value(QLatin1String("ui/language")).toString() != QLatin1String("en_US")) {
        return fail(StudioUi::tr("Language was not stored"));
    }
    if (!StudioI18n::instance()->setLanguage(QLatin1String("zh_CN"))) {
        return fail(StudioUi::tr("zh_CN catalog did not translate the boundary"));
    }
    QApplication::processEvents();
    if (boundary->text() == QLatin1String("Runtime displays are outside this module")
        || dbmaintNav->text() != dbmaintLabel
        || realtimeNav->text() != realtimeLabel) {
        return fail(StudioUi::tr("Chinese label for realtime data is missing"));
    }

    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        const char* navNames[] = {
            "nav.primary", "nav.points", "nav.ports", "nav.nodes",
            "nav.messages", "nav.users", "nav.access", "nav.database",
            "nav.dbmaint", "nav.realtime"
        };
        const QString fileNames[] = {
            QString::fromLatin1("01-primary.png"),
            QString::fromLatin1("02-points.png"),
            QString::fromLatin1("03-ports.png"),
            QString::fromLatin1("04-nodes.png"),
            QString::fromLatin1("05-messages.png"),
            QString::fromLatin1("06-users.png"),
            QString::fromLatin1("07-access.png"),
            QString::fromLatin1("08-database.png"),
            QString::fromLatin1("09-dbmaint.png"),
            QString::fromLatin1("10-realtime.png")
        };
        for (int i = 0; i < kStudioPageCount; ++i) {
            QPushButton* button = window.findChild<QPushButton*>(QString::fromLatin1(navNames[i]));
            if (button == nullptr) {
                return fail(StudioUi::tr("Navigation is missing"));
            }
            button->click();
            QApplication::processEvents();
            window.grab().save(QDir(snapDir).filePath(fileNames[i]));
        }
    }

    std::fprintf(stdout, "SELF_CHECK_OK\n");
    return 0;
}
