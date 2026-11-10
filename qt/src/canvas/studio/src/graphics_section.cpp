#include "graphics_section.h"

#include "arp/canvas/register_studio.h"
#include "arp/studio/drag_mime.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/symbols/symbol_catalog.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/canvas/picture_page.h"
#include "picture_repository.h"

#include <QCoreApplication>
#include <QHash>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QTabWidget>
#include <QTreeWidget>

namespace arp {
namespace canvas {

namespace {

QString trNav(const char *text) {
    return QCoreApplication::translate("arp::canvas::GraphicsSection", text);
}

QString moduleName() {
    return trNav("图形组态");
}

QString caption(const QString &name, const QString &id) {
    return name.trimmed().isEmpty() ? id : trNav("%1（%2）").arg(name.trimmed(), id);
}

/* 一个表里某列取值相同的行号，用来按厂站、间隔、装置分组。 */
QHash<QString, QList<int> > groupRows(const arp::studio::StudioStore *store, const QString &table,
                                      const QString &column) {
    QHash<QString, QList<int> > groups;
    for (int r = 0; r < store->rowCount(table); ++r) {
        groups[store->cell(table, r, column).trimmed()].append(r);
    }
    return groups;
}

/* 图形页签：厂站 → 画面。 */
class PictureTree : public arp::studio::NavigatorTree {
public:
    PictureTree(arp::studio::StudioContext *context, QWidget *parent)
        : NavigatorTree(context, parent), m_context(context), m_repository(PictureRepository::of(context)) {
        setObjectName(QStringLiteral("nav.pictures"));
        setSearchPlaceholder(trNav("搜索画面名称"));
        connect(m_repository, &PictureRepository::changed, this, [this]() { rebuild(); });
        connect(context, &arp::studio::StudioContext::pagesChanged, this, [this](const QString &prefix) {
            if (prefix == QLatin1String("picture")) {
                rebuild();
            }
        });
        connect(this, &NavigatorTree::contextMenuRequested, this,
                [this](QTreeWidgetItem *item, const QPoint &pos) { showMenu(item, pos); });
        rebuild();
    }

private:
    void rebuild() {
        const arp::studio::StudioStore *store = m_context->store();
        beginRebuild();
        QHash<qint64, QTreeWidgetItem *> sites;
        for (int r = 0; r < store->rowCount(QStringLiteral("CFGSITE")); ++r) {
            const QString id = store->cell(QStringLiteral("CFGSITE"), r, QStringLiteral("SITEID"));
            QTreeWidgetItem *site = addNode(nullptr, caption(store->cell(QStringLiteral("CFGSITE"), r,
                                                                         QStringLiteral("SITENAME")), id),
                                            QString(), QStringLiteral("pic.site:") + id);
            site->setExpanded(true);
            sites.insert(id.toLongLong(), site);
        }
        QTreeWidgetItem *loose = nullptr;
        const QList<PictureEntry> pictures = m_repository->pictures();
        for (int i = 0; i < pictures.size(); ++i) {
            QTreeWidgetItem *parent = sites.value(pictures.at(i).siteId, nullptr);
            if (parent == nullptr) {
                if (loose == nullptr) {
                    loose = addNode(nullptr, trNav("未归厂站"), QString(), QStringLiteral("pic.site:none"));
                }
                parent = loose;
            }
            addNode(parent, caption(pictures.at(i).name, QString::number(pictures.at(i).picId)),
                    QStringLiteral("picture:%1").arg(pictures.at(i).picId));
        }
        endRebuild();
    }

    qint64 siteOf(QTreeWidgetItem *item) const {
        for (QTreeWidgetItem *p = item; p != nullptr; p = p->parent()) {
            const QString key = nodeKeyOf(p);
            if (key.startsWith(QLatin1String("pic.site:"))) {
                return key.section(QLatin1Char(':'), 1).toLongLong();
            }
        }
        return 0;
    }

    void showMenu(QTreeWidgetItem *item, const QPoint &pos) {
        const QString page = pageKeyOf(item);
        const qint64 picId = page.section(QLatin1Char(':'), 1).toLongLong();
        QMenu menu;
        QList<QAction *> edits;
        if (!page.isEmpty()) {
            menu.addAction(trNav("打开"), [this, page]() { m_context->requestOpen(page); });
            menu.addSeparator();
        }
        const qint64 site = siteOf(item);
        edits << menu.addAction(trNav("新建画面…"), [this, site]() {
            bool ok = false;
            const QString name = QInputDialog::getText(this, trNav("新建画面"), trNav("画面名称"), QLineEdit::Normal,
                                                       QString(), &ok);
            qint64 id = 0;
            QString error;
            if (ok && !m_repository->create(name, site, &id, &error)) {
                m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
            } else if (ok) {
                m_context->requestOpen(QStringLiteral("picture:%1").arg(id));
            }
        });
        if (picId > 0) {
            edits << menu.addAction(trNav("重命名…"), [this, picId]() {
                bool ok = false;
                const QString name = QInputDialog::getText(this, trNav("重命名画面"), trNav("画面名称"),
                                                           QLineEdit::Normal, m_repository->entry(picId).name, &ok);
                QString error;
                if (ok && !m_repository->rename(picId, name, &error)) {
                    m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
                }
            });
            edits << menu.addAction(trNav("复制画面…"), [this, picId]() {
                bool ok = false;
                const QString name = QInputDialog::getText(this, trNav("复制画面"), trNav("新画面名称"),
                                                           QLineEdit::Normal,
                                                           trNav("%1 副本").arg(m_repository->entry(picId).name), &ok);
                qint64 id = 0;
                QString error;
                if (ok && !m_repository->duplicate(picId, name, &id, &error)) {
                    m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
                } else if (ok) {
                    m_context->requestOpen(QStringLiteral("picture:%1").arg(id));
                }
            });
            edits << menu.addAction(trNav("删除"), [this, picId]() {
                if (QMessageBox::question(this, trNav("删除画面"),
                                          trNav("删除画面「%1」？").arg(m_repository->entry(picId).name)) !=
                    QMessageBox::Yes) {
                    return;
                }
                QString error;
                if (!m_repository->remove(picId, &error)) {
                    m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
                }
            });
        }
        for (int i = 0; i < edits.size(); ++i) {
            edits.at(i)->setEnabled(m_context->canEdit());
        }
        menu.exec(pos);
    }

    arp::studio::StudioContext *m_context;
    PictureRepository *m_repository;
};

/* 信号页签：厂站 → 间隔 → 装置 → 遥测、遥信、遥控、遥调、遥脉、遥设 → 点。点可以拖到画布上。 */
class SignalTree : public arp::studio::NavigatorTree {
public:
    SignalTree(arp::studio::StudioContext *context, QWidget *parent)
        : NavigatorTree(context, parent), m_context(context) {
        setObjectName(QStringLiteral("nav.signals"));
        connect(context->store(), &arp::studio::StudioStore::changed, this, [this]() { rebuild(); });
        rebuild();
    }

private:
    void addPoints(QTreeWidgetItem *unit, const QString &unitId, const QHash<QString, QHash<QString, QList<int> > > &rows) {
        const arp::studio::StudioStore *store = m_context->store();
        struct Kind {
            const char *table;
            const char *key;
            const char *name;
            QString title;
            int controlFilter;  // 遥控表：0 不分、1 只要无设定值（遥控）、2 只要有设定值（遥调）
        };
        const Kind kinds[] = {
            {"RTANALOG", "YCSIGNALID", "YCSIGNALNAME", trNav("遥测"), 0},
            {"RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME", trNav("遥信"), 0},
            {"RTCONTROL", "CTRLSIGNALID", "CTRLSIGNALNAME", trNav("遥控"), 1},
            {"RTCONTROL", "CTRLSIGNALID", "CTRLSIGNALNAME", trNav("遥调"), 2},
            {"RTPOWER", "YMSIGNALID", "YMSIGNALNAME", trNav("遥脉"), 0},
            {"ARPSET", "YSSIGNALID", "YSSIGNALNAME", trNav("遥设"), 0},
        };
        for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
            const QString table = QLatin1String(kinds[k].table);
            const QList<int> list = rows.value(table).value(unitId);
            QTreeWidgetItem *group = nullptr;
            for (int i = 0; i < list.size(); ++i) {
                const int r = list.at(i);
                if (kinds[k].controlFilter != 0) {
                    const bool setpoint = !store->cell(table, r, QStringLiteral("SETTINGVALUE")).isEmpty();
                    if ((kinds[k].controlFilter == 2) != setpoint) {
                        continue;
                    }
                }
                if (group == nullptr) {
                    group = addNode(unit, kinds[k].title, QString(),
                                    QStringLiteral("sig.kind:%1:%2:%3").arg(unitId, table).arg(k));
                }
                const QString id = store->cell(table, r, QLatin1String(kinds[k].key));
                QTreeWidgetItem *point = addNode(group, caption(store->cell(table, r, QLatin1String(kinds[k].name)), id),
                                                 QString(), QStringLiteral("sig.point:%1:%2").arg(table, id));
                point->setToolTip(0, table + QLatin1Char(':') + id);
                setDragData(point, QLatin1String(arp::studio::kSignalMimeType),
                            arp::studio::signalMimeData(table, id));
            }
        }
    }

    void rebuild() {
        const arp::studio::StudioStore *store = m_context->store();
        beginRebuild();
        QHash<QString, QHash<QString, QList<int> > > points;
        const char *tables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};
        for (size_t t = 0; t < sizeof(tables) / sizeof(tables[0]); ++t) {
            points.insert(QLatin1String(tables[t]), groupRows(store, QLatin1String(tables[t]), QStringLiteral("UNITID")));
        }
        const QHash<QString, QList<int> > baysBySite = groupRows(store, QStringLiteral("CFGBAY"), QStringLiteral("SITEID"));
        const QHash<QString, QList<int> > unitsByBay =
            groupRows(store, QStringLiteral("RTUNITINFO"), QStringLiteral("BAYID"));
        for (int s = 0; s < store->rowCount(QStringLiteral("CFGSITE")); ++s) {
            const QString siteId = store->cell(QStringLiteral("CFGSITE"), s, QStringLiteral("SITEID"));
            QTreeWidgetItem *site = addNode(
                nullptr, caption(store->cell(QStringLiteral("CFGSITE"), s, QStringLiteral("SITENAME")), siteId),
                QString(), QStringLiteral("sig.site:") + siteId);
            const QList<int> bays = baysBySite.value(siteId.trimmed());
            for (int b = 0; b < bays.size(); ++b) {
                const QString bayId = store->cell(QStringLiteral("CFGBAY"), bays.at(b), QStringLiteral("BAYID"));
                QTreeWidgetItem *bay = addNode(
                    site, caption(store->cell(QStringLiteral("CFGBAY"), bays.at(b), QStringLiteral("BAYNAME")), bayId),
                    QString(), QStringLiteral("sig.bay:") + bayId);
                const QList<int> units = unitsByBay.value(bayId.trimmed());
                for (int u = 0; u < units.size(); ++u) {
                    const QString unitId = store->cell(QStringLiteral("RTUNITINFO"), units.at(u), QStringLiteral("UNITID"));
                    QTreeWidgetItem *unit = addNode(
                        bay,
                        caption(store->cell(QStringLiteral("RTUNITINFO"), units.at(u), QStringLiteral("UNITNAME")), unitId),
                        QString(), QStringLiteral("sig.unit:") + unitId);
                    addPoints(unit, unitId.trimmed(), points);
                }
            }
        }
        endRebuild();
    }

    arp::studio::StudioContext *m_context;
};

/* 设备页签：厂站 → 间隔 → 一次设备。设备可以拖到画布上。 */
class EquipTree : public arp::studio::NavigatorTree {
public:
    EquipTree(arp::studio::StudioContext *context, QWidget *parent)
        : NavigatorTree(context, parent), m_context(context) {
        setObjectName(QStringLiteral("nav.equips"));
        connect(context->store(), &arp::studio::StudioStore::changed, this, [this]() { rebuild(); });
        rebuild();
    }

private:
    void rebuild() {
        const arp::studio::StudioStore *store = m_context->store();
        beginRebuild();
        QHash<QString, QString> typeNames;
        for (int r = 0; r < store->rowCount(QStringLiteral("STDEQUIPTYPE")); ++r) {
            typeNames.insert(store->cell(QStringLiteral("STDEQUIPTYPE"), r, QStringLiteral("EQUIPTYPEID")).trimmed(),
                             store->cell(QStringLiteral("STDEQUIPTYPE"), r, QStringLiteral("EQUIPTYPENAME")));
        }
        const QHash<QString, QList<int> > baysBySite = groupRows(store, QStringLiteral("CFGBAY"), QStringLiteral("SITEID"));
        const QHash<QString, QList<int> > equipsByBay = groupRows(store, QStringLiteral("CFGEQUIP"), QStringLiteral("BAYID"));
        for (int s = 0; s < store->rowCount(QStringLiteral("CFGSITE")); ++s) {
            const QString siteId = store->cell(QStringLiteral("CFGSITE"), s, QStringLiteral("SITEID"));
            QTreeWidgetItem *site = addNode(
                nullptr, caption(store->cell(QStringLiteral("CFGSITE"), s, QStringLiteral("SITENAME")), siteId),
                QString(), QStringLiteral("eq.site:") + siteId);
            const QList<int> bays = baysBySite.value(siteId.trimmed());
            for (int b = 0; b < bays.size(); ++b) {
                const QString bayId = store->cell(QStringLiteral("CFGBAY"), bays.at(b), QStringLiteral("BAYID"));
                QTreeWidgetItem *bay = addNode(
                    site, caption(store->cell(QStringLiteral("CFGBAY"), bays.at(b), QStringLiteral("BAYNAME")), bayId),
                    QString(), QStringLiteral("eq.bay:") + bayId);
                const QList<int> equips = equipsByBay.value(bayId.trimmed());
                for (int e = 0; e < equips.size(); ++e) {
                    const QString id = store->cell(QStringLiteral("CFGEQUIP"), equips.at(e), QStringLiteral("EQUIPID"));
                    const QString type =
                        typeNames.value(store->cell(QStringLiteral("CFGEQUIP"), equips.at(e), QStringLiteral("EQUIPTYPE")).trimmed());
                    QTreeWidgetItem *item = addNode(
                        bay, caption(store->cell(QStringLiteral("CFGEQUIP"), equips.at(e), QStringLiteral("EQUIPNAME")), id),
                        QString(), QStringLiteral("eq.equip:") + id);
                    item->setToolTip(0, type);
                    setDragData(item, QLatin1String(arp::studio::kEquipMimeType), id.toUtf8());
                }
            }
        }
        endRebuild();
    }

    arp::studio::StudioContext *m_context;
};

/* 模板页签：符号组 → 图元。库里有 SYMBOLGRPINFO、SYMBOLFILEINFO 的行就用库里的，否则用内置目录。 */
class SymbolTree : public arp::studio::NavigatorTree {
public:
    SymbolTree(arp::studio::StudioContext *context, QWidget *parent) : NavigatorTree(context, parent) {
        setObjectName(QStringLiteral("nav.symbols"));
        setSearchPlaceholder(trNav("搜索图元名称"));
        const arp::studio::StudioStore *store = context->store();
        QList<QPair<qint64, QString> > groups;
        QHash<qint64, QList<QPair<qint64, QString> > > symbolsOf;
        if (store->rowCount(QStringLiteral("SYMBOLFILEINFO")) > 0) {
            for (int r = 0; r < store->rowCount(QStringLiteral("SYMBOLGRPINFO")); ++r) {
                groups.append(qMakePair(store->cell(QStringLiteral("SYMBOLGRPINFO"), r, QStringLiteral("GRPID")).toLongLong(),
                                        store->cell(QStringLiteral("SYMBOLGRPINFO"), r, QStringLiteral("GRPNAME"))));
            }
            for (int r = 0; r < store->rowCount(QStringLiteral("SYMBOLFILEINFO")); ++r) {
                symbolsOf[store->cell(QStringLiteral("SYMBOLFILEINFO"), r, QStringLiteral("GRPID")).toLongLong()].append(
                    qMakePair(store->cell(QStringLiteral("SYMBOLFILEINFO"), r, QStringLiteral("GRAID")).toLongLong(),
                              store->cell(QStringLiteral("SYMBOLFILEINFO"), r, QStringLiteral("GRANAME"))));
            }
        } else {
            const QList<arp::SYMBOLGRPINFO> builtin = symbols::SymbolCatalog::builtinGroups();
            for (int i = 0; i < builtin.size(); ++i) {
                groups.append(qMakePair(builtin.at(i).GRPID, builtin.at(i).GRPNAME));
                const QVector<arp::SYMBOLFILEINFO> files = symbols::SymbolCatalog::symbolsInGroup(builtin.at(i).GRPID);
                for (int f = 0; f < files.size(); ++f) {
                    symbolsOf[builtin.at(i).GRPID].append(qMakePair(files.at(f).GRAID, files.at(f).GRANAME));
                }
            }
        }
        for (int g = 0; g < groups.size(); ++g) {
            QTreeWidgetItem *group = addNode(nullptr, caption(groups.at(g).second, QString::number(groups.at(g).first)),
                                             QString(), QStringLiteral("sym.group:%1").arg(groups.at(g).first));
            const QList<QPair<qint64, QString> > list = symbolsOf.value(groups.at(g).first);
            for (int i = 0; i < list.size(); ++i) {
                if (!symbols::SymbolKindTable::contains(static_cast<symbols::SymbolKind>(list.at(i).first))) {
                    continue;
                }
                QTreeWidgetItem *item = addNode(group, list.at(i).second, QString(),
                                                QStringLiteral("sym.kind:%1").arg(list.at(i).first));
                item->setToolTip(0, QStringLiteral("GRAID %1").arg(list.at(i).first));
                setDragData(item, QLatin1String(arp::studio::kSymbolMimeType),
                            (QString::number(list.at(i).first) + QLatin1Char('|') + list.at(i).second).toUtf8());
            }
            group->setExpanded(true);
        }
    }
};

}  // namespace

QString GraphicsSection::title() const {
    return trNav("图形组态");
}

QWidget *GraphicsSection::createWidget(arp::studio::StudioContext *context, QWidget *parent) {
    QTabWidget *tabs = new QTabWidget(parent);
    tabs->setObjectName(QStringLiteral("nav.graphics"));
    tabs->setDocumentMode(true);
    tabs->addTab(new PictureTree(context, tabs), trNav("图形"));
    tabs->addTab(new SignalTree(context, tabs), trNav("信号"));
    tabs->addTab(new EquipTree(context, tabs), trNav("设备"));
    tabs->addTab(new SymbolTree(context, tabs), trNav("模板"));
    return tabs;
}

QString GraphicsSection::selectedPageKey(QWidget *widget) const {
    QTabWidget *tabs = qobject_cast<QTabWidget *>(widget);
    arp::studio::NavigatorTree *tree =
        tabs == nullptr ? nullptr : qobject_cast<arp::studio::NavigatorTree *>(tabs->currentWidget());
    return tree == nullptr ? QString() : tree->selectedPageKey();
}

void registerStudio(arp::studio::StudioRegistry *registry) {
    registry->addSection(arp::studio::SectionOrder::kGraphics, new GraphicsSection);
    registry->addPageFactory(QStringLiteral("picture"),
                             [](const QString &key, arp::studio::StudioContext *context, QWidget *parent)
                                 -> arp::studio::ConfigPage * {
                                 const qint64 id = key.section(QLatin1Char(':'), 1).toLongLong();
                                 if (PictureRepository::of(context)->entry(id).picId != id || id <= 0) {
                                     return nullptr;
                                 }
                                 return new PicturePage(id, context, parent);
                             });
}

}  // namespace canvas
}  // namespace arp
