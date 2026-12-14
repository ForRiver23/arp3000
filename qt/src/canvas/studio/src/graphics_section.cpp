#include "graphics_section.h"

#include "arp/canvas/document.h"
#include "arp/canvas/picture_page.h"
#include "arp/canvas/picture_repository.h"
#include "arp/canvas/register_studio.h"
#include "arp/canvas/scene_association.h"
#include "arp/canvas/voltage_inference.h"
#include "arp/studio/drag_mime.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/widgets.h"
#include "store_point_catalog.h"
#include "symbol_palette.h"
#include "template_palette.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QInputDialog>
#include <QMenu>
#include <QStandardPaths>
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

QString associationProblemText(AssociationProblem problem) {
    switch (problem) {
        case AssociationProblem::Unbound:
            return trNav("图元没有关联");
        case AssociationProblem::PointMissing:
            return trNav("关联的点在点表里不存在");
        case AssociationProblem::PointSharedBySwitches:
            return trNav("同一个点被多个开关图元关联");
        case AssociationProblem::ControlSignalBayMismatch:
            return trNav("遥控关联与遥信关联不在同一个间隔");
        case AssociationProblem::VoltageConflict:
            return trNav("电压等级不一致");
    }
    return QString();
}

/* 节点名只写名称，不带编号（用户 2026-11-17「无需显示序号」）；没有名称时才用编号。 */
QString caption(const QString &name, const QString &id) {
    return name.trimmed().isEmpty() ? id : name.trimmed();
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

/* 图形页签：厂站 → 画面。新建、导入、导出接线图都在右键菜单里。 */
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
    void createPicture(qint64 site) {
        bool ok = false;
        const QString name = QInputDialog::getText(this, trNav("新建接线图"), trNav("接线图名称"),
                                                   QLineEdit::Normal, QString(), &ok);
        qint64 id = 0;
        QString error;
        if (ok && !m_repository->create(name, site, &id, &error)) {
            m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
        } else if (ok) {
            m_context->requestOpen(QStringLiteral("picture:%1").arg(id));
        }
    }

    void importPicture(qint64 site) {
        const QString path = QFileDialog::getOpenFileName(this, trNav("导入接线图"), lastDirectory(),
                                                          fileFilter());
        if (path.isEmpty()) {
            return;
        }
        rememberDirectory(path);
        qint64 id = 0;
        QString error;
        if (!m_repository->importFromFile(path, site, &id, &error)) {
            m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
            return;
        }
        m_context->report(arp::studio::MessageLevel::Info, moduleName(),
                          trNav("已导入接线图「%1」").arg(m_repository->entry(id).name));
        m_context->requestOpen(QStringLiteral("picture:%1").arg(id));
    }

    void exportPicture(qint64 picId) {
        if (picId <= 0) {
            return;
        }
        const QString name = m_repository->entry(picId).name;
        const QString suggested = QDir(lastDirectory()).filePath(name + QStringLiteral(".arppic"));
        const QString path = QFileDialog::getSaveFileName(this, trNav("导出接线图"), suggested, fileFilter());
        if (path.isEmpty()) {
            return;
        }
        rememberDirectory(path);
        QString error;
        if (!m_repository->exportToFile(picId, path, &error)) {
            m_context->report(arp::studio::MessageLevel::Error, moduleName(), error);
            return;
        }
        m_context->report(arp::studio::MessageLevel::Info, moduleName(),
                          trNav("已导出接线图「%1」到 %2").arg(name, QDir::toNativeSeparators(path)));
    }

    static QString fileFilter() {
        return trNav("接线图文件 (*.arppic)");
    }

    QString lastDirectory() const {
        return m_lastDirectory.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                                         : m_lastDirectory;
    }

    void rememberDirectory(const QString &path) {
        m_lastDirectory = QFileInfo(path).absolutePath();
    }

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
        edits << menu.addAction(trNav("新建接线图…"), [this, site]() { createPicture(site); });
        edits << menu.addAction(trNav("导入接线图…"), [this, site]() { importPicture(site); });
        if (picId > 0) {
            menu.addAction(trNav("导出接线图…"), [this, picId]() { exportPicture(picId); });
        }
        menu.addSeparator();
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
                if (!arp::ui::Notice::confirmAction(this, trNav("删除画面"),
                                                    trNav("删除画面「%1」？删除后不能恢复。")
                                                        .arg(m_repository->entry(picId).name),
                                                    trNav("删除"))) {
                    return;
                }
                // 这幅画面正开着时先关掉它的页（有未保存修改照常问），免得删了以后再保存又写回去。
                if (!m_context->closePages(QStringList()
                                           << QStringLiteral("picture:%1").arg(picId))) {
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
    QString m_lastDirectory;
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
            int controlFilter;  // 遥控表：0 不分、1 只要开关类（遥控）、2
                                // 只要调节类（遥调，controlTypeIsRegulating）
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
                // 遥控、遥调按控制类别分（与选点窗 SignalPickerDialog 同一条规则
                // controlTypeIsRegulating）。
                if (kinds[k].controlFilter != 0) {
                    const bool regulating = arp::canvas::controlTypeIsRegulating(
                        store->cell(table, r, QStringLiteral("CONTROLTYPE")).toLongLong());
                    if ((kinds[k].controlFilter == 2) != regulating) {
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
            // 不属于间隔的公用装置（BAYID 为空、0，或者间隔不在本站）：单列一组，它们的点照样能拖。
            QStringList bayIds;
            for (int b = 0; b < bays.size(); ++b) {
                bayIds.append(
                    store->cell(QStringLiteral("CFGBAY"), bays.at(b), QStringLiteral("BAYID"))
                        .trimmed());
            }
            QTreeWidgetItem *loose = nullptr;
            for (int u = 0; u < store->rowCount(QStringLiteral("RTUNITINFO")); ++u) {
                if (!arp::studio::sameKey(
                        store->cell(QStringLiteral("RTUNITINFO"), u, QStringLiteral("SITEID")),
                        siteId)) {
                    continue;
                }
                const QString bayId =
                    store->cell(QStringLiteral("RTUNITINFO"), u, QStringLiteral("BAYID")).trimmed();
                if (!bayId.isEmpty() && bayId != QLatin1String("0") && bayIds.contains(bayId)) {
                    continue;
                }
                if (loose == nullptr) {
                    loose = addNode(site, trNav("未归属间隔"), QString(),
                                    QStringLiteral("sig.bay.none:") + siteId);
                }
                const QString unitId =
                    store->cell(QStringLiteral("RTUNITINFO"), u, QStringLiteral("UNITID"));
                QTreeWidgetItem *unit = addNode(loose,
                                                caption(store->cell(QStringLiteral("RTUNITINFO"), u,
                                                                    QStringLiteral("UNITNAME")),
                                                        unitId),
                                                QString(), QStringLiteral("sig.unit:") + unitId);
                addPoints(unit, unitId.trimmed(), points);
            }
        }
        endRebuild();
    }

    arp::studio::StudioContext *m_context;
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
    // 设备页签只放图元库（用户 2026-11-19「设备页只显示图元」；2026-11-17「模板内的界面应该放置在
    // 设备内，模板有其他用途」）；「模板」页签留给自己用基础图形组合的模板图元。图元关联设备在属性窗里做。
    tabs->addTab(new SymbolPalette(context, tabs), trNav("设备"));
    tabs->addTab(new TemplatePalette(context, tabs), trNav("模板"));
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
    registry->addFullCheck(
        arp::studio::SectionOrder::kGraphics, [](arp::studio::StudioContext *context) {
            if (context == nullptr || context->checkStore() == nullptr) {
                return;
            }
            PictureRepository *repo = PictureRepository::of(context);
            const QList<PictureEntry> entries = repo->pictures();
            StorePointCatalog catalog(context->checkStore());
            const PointIndex pointIdx = catalog.pointIndex();
            const EquipVoltageMap voltages = catalog.equipVoltages();
            int issueCount = 0;

            for (int i = 0; i < entries.size(); ++i) {
                const PictureEntry &entry = entries.at(i);
                const QString key = QStringLiteral("picture:%1").arg(entry.picId);
                QString picTitle = entry.name.trimmed().isEmpty() ? key : entry.name;
                Document loadedDoc;
                const SceneData *scene = nullptr;

                PicturePage *openPic = qobject_cast<PicturePage *>(context->findOpenPage(key));
                if (openPic != nullptr && openPic->document() != nullptr) {
                    scene = &openPic->document()->sceneData();
                    picTitle = openPic->pageTitle();
                } else {
                    QString loadErr;
                    if (!repo->load(entry.picId, &loadedDoc, &loadErr)) {
                        context->report(arp::studio::MessageLevel::Error, moduleName(),
                                        trNav("接线图「%1」读取失败：%2").arg(picTitle, loadErr),
                                        key);
                        ++issueCount;
                        continue;
                    }
                    scene = &loadedDoc.sceneData();
                }

                QList<AssociationIssue> issues = arp::canvas::checkAssociations(*scene, pointIdx);
                issues += inferVoltages(*scene, voltages).issues;
                for (int k = 0; k < issues.size(); ++k) {
                    const AssociationIssue &iss = issues.at(k);
                    const QString detail =
                        iss.detail.isEmpty() ? QString()
                                             : QStringLiteral("（%1）").arg(iss.detail);
                    context->report(
                        arp::studio::MessageLevel::Warning, moduleName(),
                        trNav("%1：图元 %2 %3%4")
                            .arg(picTitle, iss.elementId, associationProblemText(iss.problem),
                                 detail),
                        key, iss.elementId);
                    ++issueCount;
                }
            }

            if (issueCount == 0) {
                context->report(arp::studio::MessageLevel::Info, moduleName(),
                                trNav("图形组态关联检查通过，共检查 %1 幅画面").arg(entries.size()));
            }
        });
}

}  // namespace canvas
}  // namespace arp
