#ifndef ARP_STUDIO_STUDIO_CHECK_HARNESS_H
#define ARP_STUDIO_STUDIO_CHECK_HARNESS_H

#include <QHash>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <functional>

class QAbstractItemModel;
class QDialog;
class QTabWidget;
class QToolBar;

namespace arp {
namespace canvas {
struct Element;
class PicturePage;
}  // namespace canvas

namespace studio {

class StudioApp;
class StudioStore;
class StudioWindow;

namespace check_detail {

void expect(bool condition, const QString &what);
void settle();
bool waitFor(const std::function<bool()> &done, int timeoutMs);
void checkIconBar(QToolBar *bar, const QString &name);

QStringList words(const char *text);
QStringList headerNames(QAbstractItemModel *model, int role);
QStringList tabTexts(const QTabWidget *tabs);

QString insertCopy(StudioStore *store, const QString &table, int fromRow,
                   const QHash<QString, QString> &values);
int rowsWhere(const StudioStore *store, const QString &table, const QString &column,
              const QString &value);
int firstRowWhere(const StudioStore *store, const QString &table, const QString &column,
                  const QString &value);
QString cellByKey(const StudioStore *store, const QString &table, const QString &key,
                  const char *column);

int elementCount(arp::canvas::PicturePage *page);
QString firstOfKind(arp::canvas::PicturePage *page, qint64 graId);
bool noRightDock(StudioWindow *window);
QDialog *openElementDialog(arp::canvas::PicturePage *page, const QString &id);
void closeDialog(QDialog *dialog);
bool pickInDialog(QDialog *dialog, const char *connectButton, const QString &kindTitle,
                  qint64 signalId);
const arp::canvas::Element *elementById(arp::canvas::PicturePage *page, const QString &id);
void checkLineAttach(arp::canvas::PicturePage *page);

void checkTemplates(StudioApp *app);
void checkIcdParsingRules();
void checkTemplatePages(StudioApp *app, StudioWindow *window);

void checkNetworkConfig(StudioApp *app, StudioWindow *window);
void checkBaysOverview(StudioApp *app, StudioWindow *window);
void checkSitesOverview(StudioApp *app, StudioWindow *window);
void checkNetworkOverviewEdit(StudioApp *app, StudioWindow *window);
void checkGridBatchEdit(StudioWindow *window);
void checkUnitListBatchEdit(StudioApp *app, StudioWindow *window);
void checkUnitAndBayRules(StudioApp *app, StudioWindow *window);

void checkNetworkAndCommNodes(StudioApp *app, StudioWindow *window);
void checkCommUndoAndLegacyMount(StudioApp *app, StudioWindow *window);

void checkGraphics(StudioApp *app, StudioWindow *window);
void checkPicturePopups(StudioWindow *window);
void checkElementDialog(StudioApp *app, StudioWindow *window);
void checkPaintBounds(StudioWindow *window);
void checkPointerEditing(StudioWindow *window);
void checkNameLabels(StudioWindow *window);
void checkSymbolPalette(StudioApp *app, StudioWindow *window);
void checkPictureFiles(StudioApp *app);
void checkBulkDelete(StudioWindow *window);

void checkEngineeringFlow(StudioApp *app, StudioWindow *window);
void checkSeqInNodeAndValidators(StudioApp *app, StudioWindow *window);

}  // namespace check_detail
}  // namespace studio
}  // namespace arp

#endif
