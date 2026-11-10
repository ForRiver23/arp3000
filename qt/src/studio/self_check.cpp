#include "self_check.h"

#include "access_policy.h"
#include "column_labels.h"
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
#include <QFormLayout>
#include <QPoint>
#include <QRect>
#include <QSettings>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QToolBar>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTreeWidget>

#include <cstdio>

namespace arp {
namespace studio {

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
        return StudioUi::tr("无法读取列定义");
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
                    return StudioUi::tr("列定义无法解析");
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
            return StudioUi::tr("结构文件缺少表 ") + table.name;
        }
        if (names.value(table.name).size() != table.columns.size()) {
            return table.name + StudioUi::tr(" 列数不一致");
        }
        for (int c = 0; c < table.columns.size(); ++c) {
            const ColumnDef& column = table.columns.at(c);
            if (names.value(table.name).at(c) != column.name
                || types.value(table.name).at(c) != column.sqlType
                || required.value(table.name).at(c) != column.notNull) {
                return table.name + QLatin1Char('.') + column.name + StudioUi::tr(" 与结构文件不一致");
            }
            const QString key = table.name + QLatin1Char('.') + column.name;
            if (defaults.contains(key)) {
                if (!column.hasDefault || column.defaultValue != defaults.value(key)) {
                    return key + StudioUi::tr(" 默认值不一致");
                }
            } else if (column.hasDefault) {
                return key + StudioUi::tr(" 多出了默认值");
            }
        }
    }
    return QString();
}

QString findSql() {
    /* 源码树里找；安装后找 <安装根>/share/arp3000/db/ghlxagc-scada/source/。 */
    const QString relative = QString::fromLatin1("db/ghlxagc-scada/source/oracle_structure.sql");
    const QString installed = QString::fromLatin1("share/arp3000/db/ghlxagc-scada/source/oracle_structure.sql");
    QStringList starts;
    starts << QDir::currentPath() << QCoreApplication::applicationDirPath();
    for (int s = 0; s < starts.size(); ++s) {
        QDir dir(starts.at(s));
        for (int i = 0; i < 8; ++i) {
            const QString candidate = dir.filePath(relative);
            if (QFile::exists(candidate)) {
                return candidate;
            }
            const QString shared = dir.filePath(installed);
            if (QFile::exists(shared)) {
                return shared;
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
        if (model->columnName(section) == name) {
            return section;
        }
    }
    return -1;
}

QString headerProblem(RecordModel* model) {
    if (model == nullptr || model->columnCount() < 1) {
        return StudioUi::tr("表头仍显示列名");
    }
    for (int section = 0; section < model->columnCount(); ++section) {
        const QString key = model->columnName(section);
        const QString shown = model->headerData(section, Qt::Horizontal, Qt::DisplayRole).toString();
        bool han = false;
        for (int i = 0; i < shown.size(); ++i) {
            if (shown.at(i).unicode() > 255) {
                han = true;
                break;
            }
        }
        if (key.isEmpty() || shown.isEmpty() || !han || shown == key || shown != columnLabel(key)) {
            return StudioUi::tr("表头仍显示列名");
        }
    }
    return QString();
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
    return studioPageTitle(page) + StudioUi::tr("：") + state;
}

bool summaryHas(QWidget* window, const QString& line) {
    QLabel* summary = window->findChild<QLabel*>(QString::fromLatin1("access.summary"));
    return summary != nullptr && summary->text().contains(line);
}

QString checkMenus(StudioWindow* window) {
    QString error;
    if (window->loginWith(StudioUi::tr("没有的人"), QString(), &error)) {
        return StudioUi::tr("不存在的用户登录成功");
    }
    if (window->loginWith(StudioUi::tr("维护"), QLatin1String("x"), &error)) {
        return StudioUi::tr("未设置口令却接受了输入");
    }
    if (!window->loginWith(StudioUi::tr("维护"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    QPushButton* loginButton = window->findChild<QPushButton*>(QString::fromLatin1("session.login"));
    if (loginButton == nullptr) {
        return StudioUi::tr("缺少登录");
    }
    loginButton->click();
    QApplication::processEvents();
    QLineEdit* password = window->findChild<QLineEdit*>(QString::fromLatin1("login.password"));
    QLabel* state = window->findChild<QLabel*>(QString::fromLatin1("login.state"));
    if (password == nullptr || state == nullptr || !password->text().isEmpty()
        || password->echoMode() != QLineEdit::Password) {
        return StudioUi::tr("登录框回显了口令");
    }
    if (state->text() != StudioUi::tr("口令未设置")) {
        return StudioUi::tr("登录没有写明口令未设置");
    }
    QComboBox* usersBox = window->findChild<QComboBox*>(QString::fromLatin1("login.user"));
    QPushButton* submit = window->findChild<QPushButton*>(QString::fromLatin1("login.submit"));
    if (usersBox == nullptr || submit == nullptr
        || usersBox->findText(StudioUi::tr("维护")) < 0
        || usersBox->findText(StudioUi::tr("监视")) < 0
        || usersBox->findText(StudioUi::tr("标准")) < 0
        || submit->text() != StudioUi::tr("登录")) {
        return StudioUi::tr("登录用户不完整");
    }
    QDialog* dialog = window->findChild<QDialog*>(QString::fromLatin1("login.dialog"));
    if (dialog == nullptr || dialog->minimumWidth() < usersBox->minimumWidth()
        || password->minimumWidth() < StudioStyle::fieldWidth()
        || dialog->width() < dialog->minimumWidth()
        || dialog->height() < dialog->minimumHeight()) {
        return StudioUi::tr("登录框裁切了字段");
    }
    QFormLayout* form = dialog->findChild<QFormLayout*>();
    QWidget* userLabel = form == nullptr ? nullptr : form->labelForField(usersBox);
    QWidget* passwordLabel = form == nullptr ? nullptr : form->labelForField(password);
    QWidget* stateLabel = form == nullptr ? nullptr : form->labelForField(state);
    QPushButton* cancel = dialog->findChild<QPushButton*>(QString::fromLatin1("login.cancel"));
    QLabel* hint = dialog->findChild<QLabel*>(QString::fromLatin1("login.hint"));
    if (userLabel == nullptr || passwordLabel == nullptr || stateLabel == nullptr
        || cancel == nullptr || hint == nullptr
        || static_cast<QLabel*>(userLabel)->text() != QString::fromUtf8("用户")
        || static_cast<QLabel*>(passwordLabel)->text() != QString::fromUtf8("口令")
        || static_cast<QLabel*>(stateLabel)->text() != QString::fromUtf8("状态")
        || submit->text() != QString::fromUtf8("登录")
        || cancel->text() != QString::fromUtf8("取消")
        || hint->text() != QString::fromUtf8("未设置口令的用户留空。已设置口令时需要输入，输入不回显，也不写入记录。")) {
        return StudioUi::tr("登录框裁切了字段");
    }
    QWidget* pieces[] = {
        usersBox, password, state, submit, cancel, userLabel, passwordLabel, stateLabel, hint
    };
    for (int piece = 0; piece < 9; ++piece) {
        const QPoint origin = pieces[piece]->mapTo(dialog, QPoint(0, 0));
        const QRect rect(origin, pieces[piece]->size());
        if (pieces[piece]->width() < 1 || pieces[piece]->height() < 1 || !dialog->rect().contains(rect)) {
            return StudioUi::tr("登录框裁切了字段");
        }
    }
    if (static_cast<QLabel*>(userLabel)->width() < StudioStyle::textWidth(QString::fromUtf8("用户"))
        || static_cast<QLabel*>(passwordLabel)->width() < StudioStyle::textWidth(QString::fromUtf8("口令"))
        || static_cast<QLabel*>(stateLabel)->width() < StudioStyle::textWidth(QString::fromUtf8("状态"))
        || usersBox->width() < StudioStyle::fieldWidth()
        || password->width() < StudioStyle::fieldWidth()) {
        return StudioUi::tr("登录框裁切了字段");
    }
    const int userY = userLabel->mapTo(dialog, QPoint(0, 0)).y();
    const int passwordY = passwordLabel->mapTo(dialog, QPoint(0, 0)).y();
    const int stateY = stateLabel->mapTo(dialog, QPoint(0, 0)).y();
    const int submitY = submit->mapTo(dialog, QPoint(0, 0)).y();
    if (!(userY < passwordY && passwordY < stateY && stateY < submitY)) {
        return StudioUi::tr("登录框裁切了字段");
    }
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
            return StudioUi::tr("维护用户看不到全部菜单");
        }
    }
    if (!summaryHas(window, grantLine(PagePrimary, StudioUi::tr("可见，可改")))
        || !summaryHas(window, grantLine(PageMessages, StudioUi::tr("可见，只读")))
        || !summaryHas(window, grantLine(PageAccess, StudioUi::tr("可见，只读")))
        || !summaryHas(window, grantLine(PageRealtime, StudioUi::tr("可见，可改")))) {
        return StudioUi::tr("维护用户的菜单结果不对");
    }
    QLabel* gap = window->findChild<QLabel*>(QString::fromLatin1("access.gap"));
    if (gap == nullptr
        || gap->text() != StudioUi::tr("对象级权限未实现：不按厂站、间隔、设备或点过滤。监视权限位和五防权限位只作为页面开关。")) {
        return StudioUi::tr("没有写明对象级权限缺口");
    }
    QTreeWidget* tree = window->findChild<QTreeWidget*>(QString::fromLatin1("tree.assets"));
    const int treeCount = countTree(tree);
    if (!window->loginWith(StudioUi::tr("监视"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    if (tree == nullptr || countTree(tree) != treeCount
        || tree->findItems(StudioUi::tr("厂站") + StudioUi::tr("（") + QLatin1String("1") + StudioUi::tr("）"),
               Qt::MatchContains | Qt::MatchRecursive).isEmpty()) {
        return StudioUi::tr("菜单隔离按对象过滤了厂站树");
    }
    if (navShown(window, "nav.primary") || navShown(window, "nav.users")
        || navShown(window, "nav.database") || navShown(window, "nav.dbmaint")
        || navShown(window, "nav.ports")
        || actionShown(window, "menu.users")) {
        return StudioUi::tr("监视用户看到了不该进入的菜单");
    }
    if (!navShown(window, "nav.points") || !navShown(window, "nav.messages")
        || !navShown(window, "nav.access") || !navShown(window, "nav.realtime")) {
        return StudioUi::tr("监视用户缺少监视菜单");
    }
    QWidget* monitorDatabase = window->findChild<QWidget*>(QString::fromLatin1("page.database"));
    QWidget* monitorDbMaint = window->findChild<QWidget*>(QString::fromLatin1("page.dbmaint"));
    if (buttonEnabled(window, "add.RTANALOG") || buttonEnabled(window, "node.swap")
        || (monitorDatabase != nullptr && monitorDatabase->isEnabled())
        || (monitorDbMaint != nullptr && monitorDbMaint->isEnabled())) {
        return StudioUi::tr("只读用户仍可修改");
    }
    if (!summaryHas(window, grantLine(PagePoints, StudioUi::tr("可见，只读")))
        || !summaryHas(window, grantLine(PageRealtime, StudioUi::tr("可见，只读")))
        || !summaryHas(window, grantLine(PagePrimary, StudioUi::tr("隐藏")))) {
        return StudioUi::tr("监视用户的菜单结果不对");
    }
    if (!window->loginWith(StudioUi::tr("标准"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    QWidget* standardPorts = window->findChild<QWidget*>(QString::fromLatin1("page.ports"));
    if (!navShown(window, "nav.ports") || !navShown(window, "nav.access")
        || navShown(window, "nav.primary") || navShown(window, "nav.points")
        || navShown(window, "nav.messages") || navShown(window, "nav.users")
        || navShown(window, "nav.nodes") || navShown(window, "nav.database")
        || navShown(window, "nav.dbmaint") || navShown(window, "nav.realtime")) {
        return StudioUi::tr("标准组没有按标准组权限隔离菜单");
    }
    if (standardPorts == nullptr || !standardPorts->isEnabled()) {
        return StudioUi::tr("标准组不能维护前置端口");
    }
    if (!summaryHas(window, grantLine(PagePorts, StudioUi::tr("可见，可改")))
        || !summaryHas(window, grantLine(PageDbMaint, StudioUi::tr("隐藏")))
        || !summaryHas(window, grantLine(PageRealtime, StudioUi::tr("隐藏")))) {
        return StudioUi::tr("标准组的菜单结果不对");
    }
    if (!window->loginWith(StudioUi::tr("维护"), QString(), &error)) {
        return error;
    }
    QApplication::processEvents();
    if (!buttonEnabled(window, "add.RTANALOG") || !buttonEnabled(window, "node.swap")) {
        return StudioUi::tr("维护用户不能修改");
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
        return fail(StudioUi::tr("示例数据没有打开"));
    }
    const QVector<TableDef>& tables = studioTables();
    for (int t = 0; t < tables.size(); ++t) {
        if (tables.at(t).name == QLatin1String("ALARMSCHEME")) {
            return fail(StudioUi::tr("不应读取告警方案表"));
        }
        const int rows = store->rowCount(tables.at(t).name);
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < tables.at(t).columns.size(); ++column) {
                const QString value = store->cell(tables.at(t).name, row, column);
                if (containsIpv4(value)) {
                    return fail(tables.at(t).name + StudioUi::tr(" 含有地址"));
                }
            }
        }
    }
    if (!store->cell(QLatin1String("CFGSITE"), 0, QLatin1String("SITENAME")).isEmpty()
        || !store->cell(QLatin1String("CFGSITE"), 0, QLatin1String("GDJNAME")).isEmpty()) {
        return fail(StudioUi::tr("示例里写了站名"));
    }
    if (!store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PASSWORD")).isEmpty()
        || store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PERSONNAME")) != StudioUi::tr("维护")) {
        return fail(StudioUi::tr("示例里写了口令"));
    }
    bool foundStandard = false;
    const int standardRows = store->rowCount(QLatin1String("STDUSERGROUPAUTHORITY"));
    for (int row = 0; row < standardRows; ++row) {
        if (store->cell(QLatin1String("STDUSERGROUPAUTHORITY"), row, QLatin1String("USERGROUPID")) == QLatin1String("3")
            && store->cell(QLatin1String("STDUSERGROUPAUTHORITY"), row, QLatin1String("GROUPAUTHORITY")) == QLatin1String("4")
            && store->cell(QLatin1String("STDUSERGROUPAUTHORITY"), row, QLatin1String("USERGROUPNAME")) == StudioUi::tr("标准")) {
            foundStandard = true;
        }
    }
    if (!foundStandard) {
        return fail(StudioUi::tr("标准组权限没有落到已有列"));
    }
    if (!store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP1")).isEmpty()
        || !store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP2")).isEmpty()
        || !store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP3")).isEmpty()) {
        return fail(StudioUi::tr("示例里写了节点地址"));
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
        return fail(StudioUi::tr("没有界面风格"));
    }
    const QString styleClass = QString::fromLatin1(QApplication::style()->metaObject()->className());
    const bool fusionBase = styleClass.contains(QLatin1String("Fusion"));
    const bool styleSheetOverFusion = StudioStyle::fusionApplied()
        && styleClass.contains(QLatin1String("StyleSheet"));
    if (!fusionBase && !styleSheetOverFusion) {
        return fail(StudioUi::tr("未使用融合风格"));
    }
    if (QApplication::font().pointSize() != StudioStyle::pointSize()
        || QApplication::font().family() != StudioStyle::fontFamily()) {
        return fail(StudioUi::tr("字体或字号不统一"));
    }
    if (!qApp->styleSheet().contains(StudioStyle::background(StudioTone::Alarm).name())
        || !qApp->styleSheet().contains(StudioStyle::background(StudioTone::Normal).name())
        || !qApp->styleSheet().contains(StudioStyle::background(StudioTone::Maintenance).name())) {
        return fail(StudioUi::tr("样式表缺少语义色"));
    }

    QStackedWidget* stack = window.findChild<QStackedWidget*>(QString::fromLatin1("pages.stack"));
    if (stack == nullptr || stack->count() != kStudioPageCount) {
        return fail(StudioUi::tr("页面数量不对"));
    }
    if (!window.findChildren<QTableWidget*>().isEmpty()) {
        return fail(StudioUi::tr("大表不应使用旧式表格"));
    }
    if (window.findChildren<QTableView*>().isEmpty()) {
        return fail(StudioUi::tr("缺少表格视图"));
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
        return fail(StudioUi::tr("页面没有组装完整"));
    }
    if (window.findChild<TablePage*>(QString::fromLatin1("page.CFGCOMMPORT")) != nullptr) {
        return fail(StudioUi::tr("端口编辑器不完整"));
    }
    if (dbmaintNav->text() != StudioUi::tr("数据库维护")) {
        return fail(StudioUi::tr("数据库维护的中文标签缺失"));
    }
    if (realtimeNav->text() != StudioUi::tr("实时数据")) {
        return fail(StudioUi::tr("实时数据的中文标签缺失"));
    }
    if (!realtime->findChildren<QTabWidget*>().isEmpty()
        || !realtime->findChildren<QAbstractButton*>().isEmpty()) {
        return fail(StudioUi::tr("出现了不允许的操作"));
    }
    if (sites->model()->columnCount() != findTable(QLatin1String("CFGSITE"))->columns.size()) {
        return fail(StudioUi::tr("厂站表列数不对"));
    }
    const QVector<TableDef>& labeled = studioTables();
    for (int t = 0; t < labeled.size(); ++t) {
        if (tableLabel(labeled.at(t).name) == StudioUi::tr("未命名表")) {
            return fail(StudioUi::tr("表头仍显示列名"));
        }
        for (int c = 0; c < labeled.at(t).columns.size(); ++c) {
            const QString key = labeled.at(t).columns.at(c).name;
            const QString shown = columnLabel(key);
            if (shown == StudioUi::tr("未命名字段") || shown == key) {
                return fail(StudioUi::tr("表头仍显示列名"));
            }
        }
    }
    RecordModel* headerModels[] = {
        sites->model(), analogs->model(), digitals->model(), users->model(),
        equips->model(), nodes->model()
    };
    for (int i = 0; i < 6; ++i) {
        const QString problem = headerProblem(headerModels[i]);
        if (!problem.isEmpty()) {
            return fail(problem);
        }
    }
    if (sites->model()->columnName(0) != QLatin1String("SITEID")
        || sites->model()->columnName(1) != QLatin1String("SITENAME")) {
        return fail(StudioUi::tr("表头没有绑定原列"));
    }
    int nameSection = columnOf(sites->model(), QLatin1String("SITENAME"));
    if (nameSection < 0 || sites->model()->rowCount() < 1) {
        return fail(StudioUi::tr("表头没有绑定原列"));
    }
    const int siteSource = sites->model()->sourceRow(0);
    if (sites->model()->data(sites->model()->index(0, nameSection), Qt::DisplayRole).toString()
        != store->cell(QLatin1String("CFGSITE"), siteSource, QLatin1String("SITENAME"))) {
        return fail(StudioUi::tr("表头没有绑定原列"));
    }
    PageSet* primaryPages = window.findChild<PageSet*>(QString::fromLatin1("page.primary"));
    QTabWidget* primaryTabs = primaryPages == nullptr ? nullptr : primaryPages->findChild<QTabWidget*>();
    if (primaryTabs == nullptr || primaryTabs->count() < 3
        || primaryTabs->tabText(0) != tableLabel(QLatin1String("CFGSITE"))
        || primaryTabs->tabText(0).contains(QLatin1String("CFGSITE"))
        || primaryTabs->tabText(1) != tableLabel(QLatin1String("CFGBAY"))
        || primaryTabs->tabText(2) != tableLabel(QLatin1String("CFGEQUIP"))) {
        return fail(StudioUi::tr("表头仍显示列名"));
    }
    RecordDialog probe(store, QLatin1String("CFGSITE"), store->blankRow(QLatin1String("CFGSITE")), -1, nullptr);
    QLabel* siteLabel = probe.findChild<QLabel*>(QString::fromLatin1("label.SITEID"));
    if (siteLabel == nullptr
        || siteLabel->text() != columnLabel(QLatin1String("SITEID"))
        || siteLabel->text() == QLatin1String("SITEID")
        || probe.windowTitle().contains(QLatin1String("CFGSITE"))) {
        return fail(StudioUi::tr("表头仍显示列名"));
    }
    if (analogs->model()->columnCount() != 57 || digitals->model()->columnCount() != 66) {
        return fail(StudioUi::tr("四遥列数不对"));
    }
    if (nodes->model()->columnCount() != 38) {
        return fail(StudioUi::tr("节点列数不对"));
    }
    if (columnOf(nodes->model(), QLatin1String("NODEIP1")) >= 0
        || columnOf(nodes->model(), QLatin1String("NODEIP2")) >= 0
        || columnOf(nodes->model(), QLatin1String("NODEIP3")) >= 0) {
        return fail(StudioUi::tr("节点页显示了地址列"));
    }
    const int passColumn = columnOf(users->model(), QLatin1String("PASSWORD"));
    if (passColumn < 0
        || users->model()->data(users->model()->index(0, passColumn), Qt::DisplayRole).toString() != StudioUi::tr("未设置")) {
        return fail(StudioUi::tr("口令未显示为未设置"));
    }
    TablePage* standard = window.findChild<TablePage*>(QString::fromLatin1("page.STDUSERGROUPAUTHORITY"));
    if (standard == nullptr || standard->model()->columnCount() != 3
        || standard->model()->columnName(0) != QLatin1String("USERGROUPID")
        || standard->model()->columnName(1) != QLatin1String("USERGROUPNAME")
        || standard->model()->columnName(2) != QLatin1String("GROUPAUTHORITY")
        || !headerProblem(standard->model()).isEmpty()) {
        return fail(StudioUi::tr("标准权限表不对"));
    }
    const QString menuError = checkMenus(&window);
    if (!menuError.isEmpty()) {
        return fail(menuError);
    }

    QLabel* normal = window.findChild<QLabel*>(QString::fromLatin1("legend.normal"));
    QLabel* alarm = window.findChild<QLabel*>(QString::fromLatin1("legend.alarm"));
    QLabel* maintenance = window.findChild<QLabel*>(QString::fromLatin1("legend.maintenance"));
    if (normal == nullptr || alarm == nullptr || maintenance == nullptr) {
        return fail(StudioUi::tr("缺少正常、告警、检修图例"));
    }
    if (normal->text() != StudioUi::tr("正常") || alarm->text() != StudioUi::tr("告警")
        || maintenance->text() != StudioUi::tr("检修")) {
        return fail(StudioUi::tr("缺少正常、告警、检修图例"));
    }
    if (normal->palette().color(QPalette::Window) != StudioStyle::background(StudioTone::Normal)
        || maintenance->palette().color(QPalette::Window) != StudioStyle::background(StudioTone::Maintenance)) {
        return fail(StudioUi::tr("告警色不一致"));
    }
    int flashingRow = -1;
    const int equipCount = store->rowCount(QLatin1String("CFGEQUIP"));
    for (int row = 0; row < equipCount; ++row) {
        if (store->cell(QLatin1String("CFGEQUIP"), row, QLatin1String("ABNORMALFLASHFLAG")) == QLatin1String("1")) {
            flashingRow = row;
            break;
        }
    }
    if (flashingRow < 0
        || alarm->palette().color(QPalette::Window) != StudioStyle::background(StudioTone::Alarm)
        || alarm->property("tone").toString() != StudioStyle::toneKey(StudioTone::Alarm)) {
        return fail(StudioUi::tr("有未复归告警时未用告警色"));
    }
    const TableDef* equipDef = findTable(QLatin1String("CFGEQUIP"));
    const int flashColumn = equipDef == nullptr ? -1 : equipDef->indexOf(QLatin1String("ABNORMALFLASHFLAG"));
    QVector<QString> flashing = store->row(QLatin1String("CFGEQUIP"), flashingRow);
    if (flashColumn < 0 || flashing.size() <= flashColumn) {
        return fail(StudioUi::tr("设备表没有示例"));
    }
    flashing[flashColumn] = QString::fromLatin1("0");
    QString flashError;
    if (!store->updateRow(QLatin1String("CFGEQUIP"), flashingRow, flashing, &flashError)) {
        return fail(flashError);
    }
    if (alarm->palette().color(QPalette::Window) == StudioStyle::background(StudioTone::Alarm)
        || alarm->property("tone").toString() == StudioStyle::toneKey(StudioTone::Alarm)) {
        return fail(StudioUi::tr("没有未复归告警时仍用了告警色"));
    }
    flashing[flashColumn] = QString::fromLatin1("1");
    if (!store->updateRow(QLatin1String("CFGEQUIP"), flashingRow, flashing, &flashError)) {
        return fail(flashError);
    }
    if (alarm->palette().color(QPalette::Window) != StudioStyle::background(StudioTone::Alarm)) {
        return fail(StudioUi::tr("有未复归告警时未用告警色"));
    }

    QTreeWidget* tree = window.findChild<QTreeWidget*>(QString::fromLatin1("tree.assets"));
    if (tree == nullptr) {
        return fail(StudioUi::tr("缺少厂站树"));
    }
    const QString siteMark = StudioUi::tr("厂站") + StudioUi::tr("（") + QLatin1String("1") + StudioUi::tr("）");
    const QList<QTreeWidgetItem*> siteItems = tree->findItems(
        siteMark, Qt::MatchContains | Qt::MatchRecursive);
    if (siteItems.isEmpty() || siteItems.first()->text(0).contains(QLatin1String("SITEID"))) {
        return fail(StudioUi::tr("树里没有厂站"));
    }
    tree->setCurrentItem(siteItems.first());
    QApplication::processEvents();
    const int flagColumn = columnOf(equips->model(), QLatin1String("ABNORMALFLASHFLAG"));
    if (flagColumn < 0 || equips->model()->rowCount() < 2) {
        return fail(StudioUi::tr("设备表没有示例"));
    }
    const QColor normalCell = equips->model()->data(
        equips->model()->index(0, flagColumn), Qt::BackgroundRole).value<QColor>();
    const QColor alarmCell = equips->model()->data(
        equips->model()->index(1, flagColumn), Qt::BackgroundRole).value<QColor>();
    if (normalCell != StudioStyle::background(StudioTone::Normal)
        || alarmCell != StudioStyle::background(StudioTone::Alarm)) {
        return fail(StudioUi::tr("设备状态颜色不一致"));
    }

    const QList<QTreeWidgetItem*> unitItems = tree->findItems(
        StudioUi::tr("装置") + StudioUi::tr("（") + QLatin1String("2") + StudioUi::tr("）"),
        Qt::MatchContains | Qt::MatchRecursive);
    if (unitItems.isEmpty()) {
        return fail(StudioUi::tr("树里没有装置"));
    }
    tree->setCurrentItem(unitItems.first());
    QApplication::processEvents();
    if (analogs->model()->rowCount() != 1 || digitals->model()->rowCount() != 0) {
        return fail(StudioUi::tr("四遥没有按当前装置过滤"));
    }

    const QString hostBefore = store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("HOSTSLAVEPROP"));
    const QString peerBefore = store->cell(QLatin1String("RTNODEINFO"), 1, QLatin1String("HOSTSLAVEPROP"));
    QPushButton* swap = window.findChild<QPushButton*>(QString::fromLatin1("node.swap"));
    if (swap == nullptr) {
        return fail(StudioUi::tr("缺少主备对调"));
    }
    swap->click();
    QApplication::processEvents();
    if (store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("HOSTSLAVEPROP")) != peerBefore
        || store->cell(QLatin1String("RTNODEINFO"), 1, QLatin1String("HOSTSLAVEPROP")) != hostBefore) {
        return fail(StudioUi::tr("主备角色没有对调"));
    }
    if (containsIpv4(store->cell(QLatin1String("RTNODEINFO"), 0, QLatin1String("NODEIP1")))) {
        return fail(StudioUi::tr("对调角色时写入了地址"));
    }

    {
        const QString secret = QString::fromLatin1("plain-secret");
        RecordDialog dialog(store, QLatin1String("CFGSYSUSER"), store->row(QLatin1String("CFGSYSUSER"), 0), 0, &window);
        QLineEdit* password = dialog.findChild<QLineEdit*>(QString::fromLatin1("edit.PASSWORD"));
        QLineEdit* person = dialog.findChild<QLineEdit*>(QString::fromLatin1("edit.PERSONNAME"));
        if (password == nullptr || person == nullptr || !password->text().isEmpty()
            || password->echoMode() != QLineEdit::Password) {
            return fail(StudioUi::tr("口令编辑框回显了原值"));
        }
        person->setText(QString::fromLatin1("1"));
        password->setText(secret);
        QString error;
        if (!dialog.submit(&error)) {
            return fail(error);
        }
        if (!password->text().isEmpty()) {
            return fail(StudioUi::tr("保存后仍回显口令"));
        }
        const QVector<QString> saved = dialog.values();
        for (int i = 0; i < saved.size(); ++i) {
            if (saved.at(i).contains(secret)) {
                return fail(StudioUi::tr("口令被写入记录"));
            }
        }
        if (!users->commitDialog(&dialog, &error)) {
            return fail(error);
        }
        if (store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PASSWORD")) != passwordMark()) {
            return fail(StudioUi::tr("口令标记不正确"));
        }
        if (users->model()->data(users->model()->index(0, passColumn), Qt::DisplayRole).toString() != StudioUi::tr("已设置")) {
            return fail(StudioUi::tr("口令未显示为已设置"));
        }
        QPushButton* loginAgain = window.findChild<QPushButton*>(QString::fromLatin1("session.login"));
        if (loginAgain == nullptr) {
            return fail(StudioUi::tr("缺少登录"));
        }
        loginAgain->click();
        QApplication::processEvents();
        QLabel* stateNow = window.findChild<QLabel*>(QString::fromLatin1("login.state"));
        QLineEdit* passwordNow = window.findChild<QLineEdit*>(QString::fromLatin1("login.password"));
        if (stateNow == nullptr || passwordNow == nullptr || !passwordNow->text().isEmpty()
            || passwordNow->echoMode() != QLineEdit::Password
            || stateNow->text() != StudioUi::tr("口令已设置")) {
            return fail(StudioUi::tr("登录没有写明口令已设置"));
        }
        QDialog* loginDialog = window.findChild<QDialog*>(QString::fromLatin1("login.dialog"));
        if (loginDialog != nullptr) {
            loginDialog->hide();
        }
        if (storeHasSecret(store, secret)) {
            return fail(StudioUi::tr("内存里保留了口令"));
        }
        const QString typed = QString::fromLatin1("typed-once");
        QString loginError;
        if (window.loginWith(QLatin1String("1"), QString(), &loginError)) {
            return fail(StudioUi::tr("空口令通过了已设置用户"));
        }
        if (!window.loginWith(QLatin1String("1"), typed, &loginError)) {
            return fail(loginError);
        }
        if (storeHasSecret(store, typed)
            || store->cell(QLatin1String("CFGSYSUSER"), 0, QLatin1String("PASSWORD")) != passwordMark()) {
            return fail(StudioUi::tr("登录输入被写入记录"));
        }
        QSettings settings;
        const QStringList keys = settings.allKeys();
        for (int i = 0; i < keys.size(); ++i) {
            const QString key = keys.at(i);
            if (key.contains(QLatin1String("password"), Qt::CaseInsensitive)
                || key.contains(QLatin1String("口令"))
                || settings.value(key).toString().contains(typed)) {
                return fail(StudioUi::tr("口令写入了设置"));
            }
        }
    }

    const QList<QLineEdit*> dbEdits = database->findChildren<QLineEdit*>();
    for (int i = 0; i < dbEdits.size(); ++i) {
        if (dbEdits.at(i)->echoMode() == QLineEdit::Password) {
            return fail(StudioUi::tr("数据库挂载点接受口令输入"));
        }
    }
    if (!dbmaint->findChildren<QAbstractButton*>().isEmpty()) {
        return fail(StudioUi::tr("出现了不允许的操作"));
    }

    const QList<QAbstractButton*> buttons = window.findChildren<QAbstractButton*>();
    for (int i = 0; i < buttons.size(); ++i) {
        const QString text = buttons.at(i)->text();
        if (text.contains(StudioUi::tr("发送")) || text.contains(StudioUi::tr("构造")) || text.contains(StudioUi::tr("组帧"))
            || text.contains(StudioUi::tr("下发")) || text == StudioUi::tr("运行画面")
            || text.contains(StudioUi::tr("组态保存")) || text.contains(StudioUi::tr("主备库同步"))
            || text.contains(StudioUi::tr("导入")) || text.contains(StudioUi::tr("导出"))
            || text.contains(StudioUi::tr("升级")) || text.contains(StudioUi::tr("备份"))
            || text.contains(StudioUi::tr("清理"))) {
            return fail(StudioUi::tr("出现了不允许的操作"));
        }
    }
    const QList<QAction*> actions = window.findChildren<QAction*>();
    for (int i = 0; i < actions.size(); ++i) {
        const QString text = actions.at(i)->text();
        if (text.contains(StudioUi::tr("发送")) || text.contains(StudioUi::tr("构造")) || text == StudioUi::tr("运行画面")
            || text.contains(StudioUi::tr("组态保存")) || text.contains(StudioUi::tr("主备库同步"))
            || text.contains(StudioUi::tr("导入")) || text.contains(StudioUi::tr("导出"))
            || text.contains(StudioUi::tr("升级")) || text.contains(StudioUi::tr("备份"))
            || text.contains(StudioUi::tr("清理"))) {
            return fail(StudioUi::tr("菜单里出现了不允许的操作"));
        }
    }
    const QList<QWidget*> widgets = window.findChildren<QWidget*>();
    for (int i = 0; i < widgets.size(); ++i) {
        if (insideMountedPage(widgets.at(i))) {
            continue;
        }
        if (!widgets.at(i)->styleSheet().isEmpty()) {
            return fail(StudioUi::tr("样式散落在窗体上"));
        }
    }
    QSplitter* split = window.findChild<QSplitter*>(QString::fromLatin1("split.main"));
    if (split == nullptr || split->sizes().size() != 2 || split->sizes().at(0) >= split->sizes().at(1)) {
        return fail(StudioUi::tr("分割比例不对"));
    }
    QScrollArea* navScroll = window.findChild<QScrollArea*>(QString::fromLatin1("nav.scroll"));
    QScrollArea* shellScroll = window.findChild<QScrollArea*>(QString::fromLatin1("shell.scroll"));
    QToolBar* navBar = window.findChild<QToolBar*>(QString::fromLatin1("nav.bar"));
    QWidget* treeSide = split->widget(0);
    QWidget* pageSide = split->widget(1);
    if (navScroll == nullptr || shellScroll == nullptr || navBar == nullptr
        || treeSide == nullptr || pageSide == nullptr
        || navScroll->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff
        || shellScroll->widget() != split
        || navBar->minimumHeight() < 1
        || treeSide->minimumWidth() < 1
        || pageSide->minimumWidth() < 1
        || pageSide->minimumWidth() <= treeSide->minimumWidth()) {
        return fail(StudioUi::tr("停靠把页面裁切了"));
    }
    const QSize view = shellScroll->viewport()->size();
    if (view.width() > 1 && view.height() > 1
        && (split->width() + 1 < view.width() || split->height() + 1 < view.height())) {
        return fail(StudioUi::tr("主内容没有占满窗口"));
    }
    const QSize opened = window.size();
    window.resize(qMax(1, treeSide->minimumWidth() / 2), qMax(1, pageSide->minimumHeight() / 2));
    QApplication::processEvents();
    const bool scrolls = shellScroll->horizontalScrollBar()->maximum() > 0
        || shellScroll->verticalScrollBar()->maximum() > 0;
    window.resize(opened);
    QApplication::processEvents();
    if (!scrolls) {
        return fail(StudioUi::tr("缩小后不能滚动"));
    }
    if (!store->dataSourceText().contains(StudioUi::tr("内存"))) {
        return fail(StudioUi::tr("没有标明内存示例"));
    }
    const QString boundaryZh = QString::fromUtf8("运行画面不在本模块");
    QLabel* boundary = window.findChild<QLabel*>(QString::fromLatin1("boundary.client"));
    if (boundary == nullptr || boundary->text() != boundaryZh
        || StudioUi::tr("运行画面不在本模块") != boundaryZh) {
        return fail(StudioUi::tr("中文界面没有保持运行画面边界"));
    }
    if (StudioI18n::instance() == nullptr
        || !StudioI18n::instance()->setLanguage(QLatin1String("en_US"))) {
        return fail(StudioUi::tr("英文界面没有切换运行画面边界"));
    }
    QApplication::processEvents();
    if (boundary->text() != QLatin1String("Runtime displays are outside this module")) {
        return fail(StudioUi::tr("英文界面没有切换运行画面边界"));
    }
    QSettings settings;
    if (settings.value(QLatin1String("ui/language")).toString() != QLatin1String("en_US")) {
        return fail(StudioUi::tr("语言没有写入设置"));
    }
    if (!StudioI18n::instance()->setLanguage(QLatin1String("zh_CN"))) {
        return fail(StudioUi::tr("中文界面没有保持运行画面边界"));
    }
    QApplication::processEvents();
    if (boundary->text() != boundaryZh
        || StudioUi::tr("运行画面不在本模块") != boundaryZh
        || dbmaintNav->text() != QString::fromUtf8("数据库维护")
        || realtimeNav->text() != QString::fromUtf8("实时数据")) {
        return fail(StudioUi::tr("实时数据的中文标签缺失"));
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
                return fail(StudioUi::tr("缺少导航"));
            }
            button->click();
            QApplication::processEvents();
            window.grab().save(QDir(snapDir).filePath(fileNames[i]));
        }
    }

    std::fprintf(stdout, "SELF_CHECK_OK\n");
    return 0;
}

}  // namespace studio
}  // namespace arp

