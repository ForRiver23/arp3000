#include "self_check.h"

#include "access_policy.h"
#include "database_page.h"
#include "field_rules.h"
#include "message_model.h"
#include "message_page.h"
#include "node_page.h"
#include "record_dialog.h"
#include "record_model.h"
#include "schema.h"
#include "store.h"
#include "studio_style.h"
#include "studio_window.h"
#include "table_page.h"
#include "textutil.h"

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
#include <QSplitter>
#include <QStackedWidget>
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
        return zh("无法读取列定义");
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
                    return zh("列定义无法解析");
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
            return zh("结构文件缺少表 ") + table.name;
        }
        if (names.value(table.name).size() != table.columns.size()) {
            return table.name + zh(" 列数不一致");
        }
        for (int c = 0; c < table.columns.size(); ++c) {
            const ColumnDef& column = table.columns.at(c);
            if (names.value(table.name).at(c) != column.name
                || types.value(table.name).at(c) != column.sqlType
                || required.value(table.name).at(c) != column.notNull) {
                return table.name + QLatin1Char('.') + column.name + zh(" 与结构文件不一致");
            }
            const QString key = table.name + QLatin1Char('.') + column.name;
            if (defaults.contains(key)) {
                if (!column.hasDefault || column.defaultValue != defaults.value(key)) {
                    return key + zh(" 默认值不一致");
                }
            } else if (column.hasDefault) {
                return key + zh(" 多出了默认值");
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

QString grantLine(int page, const char* state) {
    return studioPageTitle(page) + zh("：") + zh(state);
}

bool summaryHas(QWidget* window, const QString& line) {
    QLabel* summary = window->findChild<QLabel*>(QString::fromLatin1("access.summary"));
    return summary != nullptr && summary->text().contains(line);
}

QString checkMenus(StudioWindow* window) {
    QString error;
    if (window->loginWith(zh("没有的人"), QString(), &error)) {
        return zh("不存在的用户登录成功");
    }
    if (window->loginWith(zh("维护"), QLatin1String("x"), &error)) {
        return zh("未设置口令却接受了输入");
    }
    if (!window->loginWith(zh("维护"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    QPushButton* loginButton = window->findChild<QPushButton*>(QString::fromLatin1("session.login"));
    if (loginButton == nullptr) {
        return zh("缺少登录");
    }
    loginButton->click();
    QApplication::processEvents();
    QLineEdit* password = window->findChild<QLineEdit*>(QString::fromLatin1("login.password"));
    QLabel* state = window->findChild<QLabel*>(QString::fromLatin1("login.state"));
    if (password == nullptr || state == nullptr || !password->text().isEmpty()
        || password->echoMode() != QLineEdit::Password || state->text() != zh("未设置")) {
        return zh("登录框回显了口令");
    }
    QDialog* dialog = window->findChild<QDialog*>(QString::fromLatin1("login.dialog"));
    if (dialog != nullptr) {
        dialog->hide();
    }
    const char* navNames[] = {
        "nav.primary", "nav.points", "nav.ports", "nav.nodes",
        "nav.messages", "nav.users", "nav.access", "nav.database"
    };
    for (int i = 0; i < 8; ++i) {
        if (!navShown(window, navNames[i])) {
            return zh("维护用户看不到全部菜单");
        }
    }
    if (!summaryHas(window, grantLine(PagePrimary, "可见，可改"))
        || !summaryHas(window, grantLine(PageMessages, "可见，只读"))
        || !summaryHas(window, grantLine(PageAccess, "可见，只读"))) {
        return zh("维护用户的菜单结果不对");
    }
    QLabel* gap = window->findChild<QLabel*>(QString::fromLatin1("access.gap"));
    if (gap == nullptr || !gap->text().contains(zh("不按厂站"))) {
        return zh("没有写明对象级权限缺口");
    }
    QTreeWidget* tree = window->findChild<QTreeWidget*>(QString::fromLatin1("tree.assets"));
    const int treeCount = countTree(tree);
    if (!window->loginWith(zh("监视"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    if (tree == nullptr || countTree(tree) != treeCount
        || tree->findItems(QString::fromLatin1("SITEID=1"), Qt::MatchContains | Qt::MatchRecursive).isEmpty()) {
        return zh("菜单隔离按对象过滤了厂站树");
    }
    if (navShown(window, "nav.primary") || navShown(window, "nav.users")
        || navShown(window, "nav.database") || navShown(window, "nav.ports")
        || actionShown(window, "menu.users")) {
        return zh("监视用户看到了不该进入的菜单");
    }
    if (!navShown(window, "nav.points") || !navShown(window, "nav.messages") || !navShown(window, "nav.access")) {
        return zh("监视用户缺少监视菜单");
    }
    if (buttonEnabled(window, "add.RTANALOG") || buttonEnabled(window, "node.swap")
        || buttonEnabled(window, "db.save")) {
        return zh("只读用户仍可修改");
    }
    if (!summaryHas(window, grantLine(PagePoints, "可见，只读"))
        || !summaryHas(window, grantLine(PagePrimary, "隐藏"))) {
        return zh("监视用户的菜单结果不对");
    }
    if (!window->loginWith(zh("标准"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    if (!navShown(window, "nav.ports") || !navShown(window, "nav.access")
        || navShown(window, "nav.primary") || navShown(window, "nav.points")
        || navShown(window, "nav.messages") || navShown(window, "nav.users")
        || navShown(window, "nav.nodes") || navShown(window, "nav.database")) {
        return zh("标准组没有按 STDUSERGROUPAUTHORITY 隔离菜单");
    }
    if (!buttonEnabled(window, "add.CFGCOMMPORT")) {
        return zh("标准组不能维护前置端口");
    }
    if (!summaryHas(window, grantLine(PagePorts, "可见，可改"))) {
        return zh("标准组的菜单结果不对");
    }
    if (!window->loginWith(zh("维护"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    if (!buttonEnabled(window, "add.RTANALOG") || !buttonEnabled(window, "node.swap")) {
        return zh("维护用户不能修改");
    }
    return QString();
}

}  // namespace

int runStudioSelfCheck(const QString& snapDir) {
    StudioWindow window;
    StudioStore* store = window.store();
    if (store->rowCount(QLatin1String("CFGSITE")) < 1) {
        return fail(zh("示例数据没有打开"));
    }
    const QVector<TableDef>& tables = studioTables();
    for (int t = 0; t < tables.size(); ++t) {
        if (tables.at(t).name == QLatin1String("ALARMSCHEME")) {
            return fail(zh("不应读取 ALARMSCHEME"));
        }
        const int rows = store->rowCount(tables.at(t).name);
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < tables.at(t).columns.size(); ++column) {
                const QString value = store->cell(tables.at(t).name, row, column);
                if (containsIpv4(value)) {
                    return fail(tables.at(t).name + zh(" 含有地址"));
                }
            }
        }
    }
    if (!store->cell(QLatin1String("CFGSITE"), 0, QLatin1String("SITENAME")).isEmpty()
        || !store->cell(QLatin1String("CFGSITE"), 0, QLatin1String("GDJNAME")).isEmpty()) {
        return fail(zh("示例里写了站名"));
    }
    if (!store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PASSWORD")).isEmpty()
        || store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PERSONNAME")) != zh("维护")) {
        return fail(zh("示例里写了口令"));
    }
    bool foundStandard = false;
    const int standardRows = store->rowCount(QLatin1String("STDUSERGROUPAUTHORITY"));
    for (int row = 0; row < standardRows; ++row) {
        if (store->cell(QLatin1String("STDUSERGROUPAUTHORITY"), row, QLatin1String("USERGROUPID")) == QLatin1String("3")
            && store->cell(QLatin1String("STDUSERGROUPAUTHORITY"), row, QLatin1String("GROUPAUTHORITY")) == QLatin1String("4")
            && store->cell(QLatin1String("STDUSERGROUPAUTHORITY"), row, QLatin1String("USERGROUPNAME")) == zh("标准")) {
            foundStandard = true;
        }
    }
    if (!foundStandard) {
        return fail(zh("标准组权限没有落到已有列"));
    }
    if (!store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP1")).isEmpty()
        || !store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP2")).isEmpty()
        || !store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP3")).isEmpty()) {
        return fail(zh("示例里写了节点地址"));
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
        return fail(zh("没有界面风格"));
    }
    const QString styleClass = QString::fromLatin1(QApplication::style()->metaObject()->className());
    const bool fusionBase = styleClass.contains(QLatin1String("Fusion"));
    const bool styleSheetOverFusion = StudioStyle::fusionApplied()
        && styleClass.contains(QLatin1String("StyleSheet"));
    if (!fusionBase && !styleSheetOverFusion) {
        return fail(zh("未使用 Fusion"));
    }
    if (QApplication::font().pointSize() != StudioStyle::pointSize()
        || QApplication::font().family() != StudioStyle::fontFamily()) {
        return fail(zh("字体或字号不统一"));
    }
    if (!qApp->styleSheet().contains(StudioStyle::background(StudioTone::Alarm).name())
        || !qApp->styleSheet().contains(StudioStyle::background(StudioTone::Normal).name())
        || !qApp->styleSheet().contains(StudioStyle::background(StudioTone::Maintenance).name())) {
        return fail(zh("样式表缺少语义色"));
    }

    QStackedWidget* stack = window.findChild<QStackedWidget*>(QString::fromLatin1("pages.stack"));
    if (stack == nullptr || stack->count() != kStudioPageCount) {
        return fail(zh("页面数量不对"));
    }
    if (!window.findChildren<QTableWidget*>().isEmpty()) {
        return fail(zh("大表不应使用 QTableWidget"));
    }
    if (window.findChildren<QTableView*>().isEmpty()) {
        return fail(zh("缺少 QTableView"));
    }

    TablePage* sites = window.findChild<TablePage*>(QString::fromLatin1("page.CFGSITE"));
    TablePage* analogs = window.findChild<TablePage*>(QString::fromLatin1("page.RTANALOG"));
    TablePage* digitals = window.findChild<TablePage*>(QString::fromLatin1("page.RTDIGITAL"));
    TablePage* ports = window.findChild<TablePage*>(QString::fromLatin1("page.CFGCOMMPORT"));
    TablePage* users = window.findChild<TablePage*>(QString::fromLatin1("page.CFGSYSUSER"));
    TablePage* equips = window.findChild<TablePage*>(QString::fromLatin1("page.CFGEQUIP"));
    NodePage* nodes = window.findChild<NodePage*>(QString::fromLatin1("page.nodes"));
    MessagePage* messages = window.findChild<MessagePage*>(QString::fromLatin1("page.messages"));
    DatabasePage* database = window.findChild<DatabasePage*>(QString::fromLatin1("page.database"));
    if (sites == nullptr || analogs == nullptr || digitals == nullptr || ports == nullptr
        || users == nullptr || equips == nullptr || nodes == nullptr || messages == nullptr
        || database == nullptr) {
        return fail(zh("页面没有组装完整"));
    }
    if (sites->model()->columnCount() != findTable(QLatin1String("CFGSITE"))->columns.size()) {
        return fail(zh("CFGSITE 列数不对"));
    }
    if (sites->model()->headerData(0, Qt::Horizontal, Qt::DisplayRole).toString() != QLatin1String("SITEID")
        || sites->model()->headerData(1, Qt::Horizontal, Qt::DisplayRole).toString() != QLatin1String("SITENAME")) {
        return fail(zh("字段名与列名不一致"));
    }
    if (analogs->model()->columnCount() != 57 || digitals->model()->columnCount() != 66) {
        return fail(zh("四遥列数不对"));
    }
    if (nodes->model()->columnCount() != 38) {
        return fail(zh("节点列数不对"));
    }
    if (columnOf(nodes->model(), QLatin1String("NODEIP1")) >= 0
        || columnOf(nodes->model(), QLatin1String("NODEIP2")) >= 0
        || columnOf(nodes->model(), QLatin1String("NODEIP3")) >= 0) {
        return fail(zh("节点页显示了地址列"));
    }
    if (messages->model()->rowCount() != studioMessageCategories().size()
        || messages->model()->columnCount() != 6) {
        return fail(zh("报文表不对"));
    }
    if (messages->model()->headerData(0, Qt::Horizontal, Qt::DisplayRole).toString() != zh("时间")
        || messages->model()->headerData(5, Qt::Horizontal, Qt::DisplayRole).toString() != zh("十六进制原文")) {
        return fail(zh("报文列名不对"));
    }
    const QModelIndex messageIndex = messages->model()->index(0, 0);
    if (messages->model()->flags(messageIndex).testFlag(Qt::ItemIsEditable)) {
        return fail(zh("报文表可以编辑"));
    }
    QSet<QString> seenCategories;
    for (int row = 0; row < messages->model()->rowCount(); ++row) {
        seenCategories.insert(messages->model()->data(messages->model()->index(row, 4), Qt::DisplayRole).toString());
    }
    const QStringList categories = studioMessageCategories();
    for (int i = 0; i < categories.size(); ++i) {
        if (!seenCategories.contains(categories.at(i))) {
            return fail(zh("报文类别缺失"));
        }
    }

    const int passColumn = columnOf(users->model(), QLatin1String("PASSWORD"));
    if (passColumn < 0
        || users->model()->data(users->model()->index(0, passColumn), Qt::DisplayRole).toString() != zh("未设置")) {
        return fail(zh("PASSWORD 未显示为未设置"));
    }
    TablePage* standard = window.findChild<TablePage*>(QString::fromLatin1("page.STDUSERGROUPAUTHORITY"));
    if (standard == nullptr || standard->model()->columnCount() != 3
        || standard->model()->headerData(0, Qt::Horizontal, Qt::DisplayRole).toString() != QLatin1String("USERGROUPID")
        || standard->model()->headerData(1, Qt::Horizontal, Qt::DisplayRole).toString() != QLatin1String("USERGROUPNAME")
        || standard->model()->headerData(2, Qt::Horizontal, Qt::DisplayRole).toString() != QLatin1String("GROUPAUTHORITY")) {
        return fail(zh("标准权限表不对"));
    }
    const QString menuError = checkMenus(&window);
    if (!menuError.isEmpty()) {
        return fail(menuError);
    }

    QLabel* normal = window.findChild<QLabel*>(QString::fromLatin1("legend.normal"));
    QLabel* alarm = window.findChild<QLabel*>(QString::fromLatin1("legend.alarm"));
    QLabel* maintenance = window.findChild<QLabel*>(QString::fromLatin1("legend.maintenance"));
    if (normal == nullptr || alarm == nullptr || maintenance == nullptr) {
        return fail(zh("缺少正常、告警、检修图例"));
    }
    if (normal->palette().color(QPalette::Window) != StudioStyle::background(StudioTone::Normal)
        || alarm->palette().color(QPalette::Window) != StudioStyle::background(StudioTone::Alarm)
        || maintenance->palette().color(QPalette::Window) != StudioStyle::background(StudioTone::Maintenance)) {
        return fail(zh("告警色不一致"));
    }

    QTreeWidget* tree = window.findChild<QTreeWidget*>(QString::fromLatin1("tree.assets"));
    if (tree == nullptr) {
        return fail(zh("缺少厂站树"));
    }
    const QList<QTreeWidgetItem*> siteItems = tree->findItems(
        QString::fromLatin1("SITEID=1"), Qt::MatchContains | Qt::MatchRecursive);
    if (siteItems.isEmpty()) {
        return fail(zh("树里没有厂站"));
    }
    tree->setCurrentItem(siteItems.first());
    QApplication::processEvents();
    const int flagColumn = columnOf(equips->model(), QLatin1String("ABNORMALFLASHFLAG"));
    if (flagColumn < 0 || equips->model()->rowCount() < 2) {
        return fail(zh("设备表没有示例"));
    }
    const QColor normalCell = equips->model()->data(
        equips->model()->index(0, flagColumn), Qt::BackgroundRole).value<QColor>();
    const QColor alarmCell = equips->model()->data(
        equips->model()->index(1, flagColumn), Qt::BackgroundRole).value<QColor>();
    if (normalCell != StudioStyle::background(StudioTone::Normal)
        || alarmCell != StudioStyle::background(StudioTone::Alarm)) {
        return fail(zh("设备状态颜色不一致"));
    }

    const QList<QTreeWidgetItem*> unitItems = tree->findItems(
        QString::fromLatin1("UNITID=2"), Qt::MatchContains | Qt::MatchRecursive);
    if (unitItems.isEmpty()) {
        return fail(zh("树里没有装置"));
    }
    tree->setCurrentItem(unitItems.first());
    QApplication::processEvents();
    if (analogs->model()->rowCount() != 1 || digitals->model()->rowCount() != 0) {
        return fail(zh("四遥没有按当前装置过滤"));
    }

    const QString hostBefore = store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("HOSTSLAVEPROP"));
    const QString peerBefore = store->cell(QLatin1String("RTNODEINFO"), 1, QLatin1String("HOSTSLAVEPROP"));
    QPushButton* swap = window.findChild<QPushButton*>(QString::fromLatin1("node.swap"));
    if (swap == nullptr) {
        return fail(zh("缺少主备对调"));
    }
    swap->click();
    QApplication::processEvents();
    if (store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("HOSTSLAVEPROP")) != peerBefore
        || store->cell(QLatin1String("RTNODEINFO"), 1, QLatin1String("HOSTSLAVEPROP")) != hostBefore) {
        return fail(zh("主备角色没有对调"));
    }
    if (containsIpv4(store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP1")))) {
        return fail(zh("对调角色时写入了地址"));
    }

    {
        const QString secret = QString::fromLatin1("plain-secret");
        RecordDialog dialog(store, QLatin1String("CFGSYSUSER"), store->row(QLatin1String("CFGSYSUSER"), 0), 0, &window);
        QLineEdit* password = dialog.findChild<QLineEdit*>(QString::fromLatin1("edit.PASSWORD"));
        QLineEdit* person = dialog.findChild<QLineEdit*>(QString::fromLatin1("edit.PERSONNAME"));
        if (password == nullptr || person == nullptr || !password->text().isEmpty()
            || password->echoMode() != QLineEdit::Password) {
            return fail(zh("口令编辑框回显了原值"));
        }
        person->setText(QString::fromLatin1("1"));
        password->setText(secret);
        QString error;
        if (!dialog.submit(&error)) {
            return fail(error);
        }
        if (!password->text().isEmpty()) {
            return fail(zh("保存后仍回显口令"));
        }
        const QVector<QString> saved = dialog.values();
        for (int i = 0; i < saved.size(); ++i) {
            if (saved.at(i).contains(secret)) {
                return fail(zh("口令被写入记录"));
            }
        }
        if (!users->commitDialog(&dialog, &error)) {
            return fail(error);
        }
        if (store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PASSWORD")) != passwordMark()) {
            return fail(zh("口令标记不正确"));
        }
        if (users->model()->data(users->model()->index(0, passColumn), Qt::DisplayRole).toString() != zh("已设置")) {
            return fail(zh("PASSWORD 未显示为已设置"));
        }
        if (storeHasSecret(store, secret)) {
            return fail(zh("内存里保留了口令"));
        }
        const QString typed = QString::fromLatin1("typed-once");
        QString loginError;
        if (window.loginWith(QLatin1String("1"), QString(), &loginError)) {
            return fail(zh("空口令通过了已设置用户"));
        }
        if (!window.loginWith(QLatin1String("1"), typed, &loginError)) {
            return fail(loginError);
        }
        if (storeHasSecret(store, typed)
            || store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PASSWORD")) != passwordMark()) {
            return fail(zh("登录输入被写入记录"));
        }
    }

    QComboBox* driver = database->findChild<QComboBox*>(QString::fromLatin1("db.driver"));
    QLineEdit* host = database->findChild<QLineEdit*>(QString::fromLatin1("db.host"));
    QLabel* envName = database->findChild<QLabel*>(QString::fromLatin1("db.passwordEnv"));
    QLabel* envState = database->findChild<QLabel*>(QString::fromLatin1("db.envState"));
    if (driver == nullptr || host == nullptr || envName == nullptr || envState == nullptr
        || driver->count() != 3 || !host->text().isEmpty()
        || envName->text() != QLatin1String("ARP_DB_PASSWORD")) {
        return fail(zh("数据库页字段不对"));
    }
    const QList<QLineEdit*> dbEdits = database->findChildren<QLineEdit*>();
    for (int i = 0; i < dbEdits.size(); ++i) {
        if (dbEdits.at(i)->echoMode() == QLineEdit::Password) {
            return fail(zh("数据库页不应输入口令"));
        }
    }
    const QString secret = QString::fromLatin1("plain-secret");
    qputenv("ARP_DB_PASSWORD", secret.toUtf8());
    database->refreshEnv();
    if (envState->text() != zh("已设置") || envState->text().contains(secret) || host->text().contains(secret)) {
        qunsetenv("ARP_DB_PASSWORD");
        return fail(zh("环境变量口令被显示出来"));
    }
    const QString savedPath = QDir(QDir::tempPath()).filePath(QString::fromLatin1("arp-studio-db-check.ini"));
    QString error;
    if (!database->saveFile(savedPath, &error)) {
        qunsetenv("ARP_DB_PASSWORD");
        return fail(error);
    }
    QFile saved(savedPath);
    saved.open(QIODevice::ReadOnly);
    const QString ini = QString::fromUtf8(saved.readAll());
    saved.close();
    qunsetenv("ARP_DB_PASSWORD");
    database->refreshEnv();
    if (!ini.contains(QLatin1String("password=ARP_DB_PASSWORD")) || ini.contains(secret)) {
        return fail(zh("配置文件写入了口令"));
    }
    const QString poisoned = QDir(QDir::tempPath()).filePath(QString::fromLatin1("arp-studio-db-poison.ini"));
    QFile poison(poisoned);
    poison.open(QIODevice::WriteOnly | QIODevice::Truncate);
    poison.write("driver=mysql\nlibrary=libmysqlclient\nhost=\nport=\ndatabase=\nuser=\npassword=OtherSecretValue\n");
    poison.close();
    QString message;
    if (!database->loadFile(poisoned, &message)) {
        return fail(message);
    }
    if (message.contains(QLatin1String("OtherSecretValue")) || host->text().contains(QLatin1String("OtherSecretValue"))) {
        return fail(zh("加载配置时保留了口令"));
    }

    QPushButton* portAdd = window.findChild<QPushButton*>(QString::fromLatin1("add.CFGCOMMPORT"));
    if (portAdd == nullptr) {
        return fail(zh("缺少新增"));
    }
    RecordDialog portDialog(store, QLatin1String("CFGCOMMPORT"), store->blankRow(QLatin1String("CFGCOMMPORT")), -1, &window);
    QComboBox* typeBox = portDialog.findChild<QComboBox*>(QString::fromLatin1("edit.PORTTYPE"));
    QComboBox* protocolBox = portDialog.findChild<QComboBox*>(QString::fromLatin1("edit.PORTPROTOCOLID"));
    if (typeBox == nullptr || protocolBox == nullptr) {
        return fail(zh("端口编辑器不完整"));
    }
    const QString choices = typeBox->itemText(0) + typeBox->itemText(1) + typeBox->itemText(2);
    if (!choices.contains(zh("串口")) || !choices.contains(zh("网口")) || !choices.contains(zh("CAN"))) {
        return fail(zh("端口类型不完整"));
    }
    QString protocolText;
    for (int i = 0; i < protocolBox->count(); ++i) {
        protocolText += protocolBox->itemText(i);
    }
    if (!protocolText.contains(QLatin1String("IEC 103"))
        || !protocolText.contains(QLatin1String("IEC 104"))
        || !protocolText.contains(QLatin1String("Modbus RTU"))
        || !protocolText.contains(QLatin1String("Modbus TCP"))) {
        return fail(zh("规约选项不完整"));
    }

    const QList<QAbstractButton*> buttons = window.findChildren<QAbstractButton*>();
    for (int i = 0; i < buttons.size(); ++i) {
        const QString text = buttons.at(i)->text();
        if (text.contains(zh("发送")) || text.contains(zh("构造")) || text.contains(zh("组帧"))
            || text.contains(zh("下发")) || text == zh("运行画面")
            || text.contains(zh("组态保存")) || text.contains(zh("主备库同步"))) {
            return fail(zh("出现了不允许的操作"));
        }
    }
    const QList<QAction*> actions = window.findChildren<QAction*>();
    for (int i = 0; i < actions.size(); ++i) {
        const QString text = actions.at(i)->text();
        if (text.contains(zh("发送")) || text.contains(zh("构造")) || text == zh("运行画面")
            || text.contains(zh("组态保存")) || text.contains(zh("主备库同步"))) {
            return fail(zh("菜单里出现了不允许的操作"));
        }
    }
    const QList<QWidget*> widgets = window.findChildren<QWidget*>();
    for (int i = 0; i < widgets.size(); ++i) {
        if (!widgets.at(i)->styleSheet().isEmpty()) {
            return fail(zh("样式散落在窗体上"));
        }
    }
    QSplitter* split = window.findChild<QSplitter*>(QString::fromLatin1("split.main"));
    if (split == nullptr || split->sizes().size() != 2 || split->sizes().at(0) >= split->sizes().at(1)) {
        return fail(zh("分割比例不对"));
    }
    if (!store->dataSourceText().contains(zh("内存"))) {
        return fail(zh("没有标明内存示例"));
    }
    QLabel* boundary = window.findChild<QLabel*>(QString::fromLatin1("boundary.client"));
    if (boundary == nullptr || boundary->text() != zh("运行画面不在本模块")) {
        return fail(zh("运行画面边界不清楚"));
    }

    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        const char* navNames[] = {
            "nav.primary", "nav.points", "nav.ports", "nav.nodes",
            "nav.messages", "nav.users", "nav.access", "nav.database"
        };
        const QString fileNames[] = {
            QString::fromLatin1("01-primary.png"),
            QString::fromLatin1("02-points.png"),
            QString::fromLatin1("03-ports.png"),
            QString::fromLatin1("04-nodes.png"),
            QString::fromLatin1("05-messages.png"),
            QString::fromLatin1("06-users.png"),
            QString::fromLatin1("07-access.png"),
            QString::fromLatin1("08-database.png")
        };
        for (int i = 0; i < kStudioPageCount; ++i) {
            QPushButton* button = window.findChild<QPushButton*>(QString::fromLatin1(navNames[i]));
            if (button == nullptr) {
                return fail(zh("缺少导航"));
            }
            button->click();
            QApplication::processEvents();
            window.grab().save(QDir(snapDir).filePath(fileNames[i]));
        }
    }

    std::fprintf(stdout, "SELF_CHECK_OK\n");
    return 0;
}
