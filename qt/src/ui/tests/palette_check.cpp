#include "arp/ui/metrics.h"
#include "arp/ui/page_registry.h"
#include "arp/ui/palette.h"
#include "arp/ui/session.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"

#include <QApplication>
#include <QColor>
#include <QFontMetrics>
#include <QString>
#include <QWidget>

#include <cstdio>

namespace {

int failures = 0;

void expect(bool condition, const char *what)
{
    if (!condition) {
        std::fprintf(stderr, "arp_ui_palette_check: 失败 %s\n", what);
        ++failures;
    }
}

void checkPalette()
{
    using arp::ui::Palette;
    const QPalette palette = Palette::monitorPalette();
    expect(palette.color(QPalette::Active, QPalette::Window) == Palette::window(), "窗口底色");
    expect(Palette::window().lightness() < 80, "深色底");
    expect(palette.color(QPalette::Disabled, QPalette::Text) != palette.color(QPalette::Active, QPalette::Text),
           "禁用组字色与活动组不同");
    expect(palette.color(QPalette::Inactive, QPalette::Highlight) != palette.color(QPalette::Active, QPalette::Highlight),
           "非活动组选中色与活动组不同");
    expect(qApp->styleSheet().isEmpty(), "全程无样式表");

    const QPalette paper = Palette::paperPalette();
    expect(paper.color(QPalette::Active, QPalette::Base) == QColor(255, 255, 255), "纸面底色为白");
    expect(paper.color(QPalette::Active, QPalette::Text) == QColor(0, 0, 0), "纸面字色为黑");
    expect(paper.color(QPalette::Disabled, QPalette::Text) != paper.color(QPalette::Active, QPalette::Text),
           "纸面禁用组字色与活动组不同");
    using arp::ui::StatusColors;
    using arp::ui::StatusTone;
    expect(StatusColors::paperBackground(StatusTone::Alarm, true).lightness() > 160, "纸面告警底色是浅色");
    expect(StatusColors::paperBackground(StatusTone::Alarm, false) == QColor(255, 255, 255),
           "纸面已恢复告警退回白底");
}

void checkStatusColors()
{
    using arp::ui::StatusColors;
    using arp::ui::StatusTone;
    const QColor normal = StatusColors::background(StatusTone::Normal, true);
    expect(StatusColors::background(StatusTone::Alarm, true) != normal, "未复归告警有告警底色");
    expect(StatusColors::background(StatusTone::Alarm, false) == normal, "已恢复告警退回正常色");
    expect(StatusColors::foreground(StatusTone::LowAlarm, false) == StatusColors::foreground(StatusTone::Normal, true),
           "已恢复超下限退回正常字色");
    expect(StatusColors::background(StatusTone::CommBreak, false) != normal, "通讯中断不受复归影响");
}

void checkSession()
{
    using arp::ui::Role;
    using arp::ui::Session;
    Session session;
    expect(session.allows(Role::Anonymous), "匿名页未登录可见");
    expect(!session.allows(Role::Monitor), "监视页未登录不可见");
    session.begin(QStringLiteral("监视"), Role::Monitor);
    expect(session.allows(Role::Monitor), "监视角色可进监视页");
    expect(!session.allows(Role::Maintenance), "监视角色不可进维护页");
    session.end();
    expect(!session.isLoggedIn() && !session.allows(Role::Monitor), "退出后回到未登录");
}

void checkRegistry()
{
    using arp::ui::PageRegistry;
    using arp::ui::PageSpec;
    using arp::ui::Role;
    PageRegistry registry;
    PageSpec spec;
    spec.id = QStringLiteral("sld.main");
    spec.menuGroup = QStringLiteral("监控");
    spec.menuTitle = QStringLiteral("主接线图");
    spec.requiredRole = Role::Anonymous;
    spec.create = [](QWidget *) -> QWidget * { return nullptr; };
    expect(registry.add(spec), "首次注册成功");
    expect(!registry.add(spec), "重复 id 被拒绝");
    PageSpec empty = spec;
    empty.id.clear();
    expect(!registry.add(empty), "空 id 被拒绝");
    expect(registry.find(QStringLiteral("sld.main")) != nullptr, "按 id 查找");
    expect(registry.pages().size() == 1, "页数正确");
}

void checkSymbolColors()
{
    using arp::ui::SymbolColors;
    expect(SymbolColors::closed() != SymbolColors::open(), "合位与分位颜色不同");
    expect(SymbolColors::indeterminate() != SymbolColors::closed(), "不定态与合位颜色不同");
    expect(SymbolColors::ink(true) != SymbolColors::ink(false), "深底与浅底墨色不同");
    const double levels[] = {1000.0, 800.0, 750.0, 500.0, 330.0, 220.0, 110.0, 66.0, 60.0,
                             35.0, 20.0, 10.0, 6.0, 0.4};
    for (unsigned i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        expect(SymbolColors::hasVoltage(levels[i]), "电压等级有配色");
    }
    expect(!SymbolColors::hasVoltage(154.0), "表外电压等级无配色");
    // 有 RGB 出处的几级按 DL/T 1230 送审稿逐值核对（docs/ui/sld-style.md 第 3 节）。
    expect(SymbolColors::voltage(500.0) == QColor(255, 0, 0), "500 kV 为红");
    expect(SymbolColors::voltage(220.0) == QColor(128, 0, 128), "220 kV 为紫");
    expect(SymbolColors::voltage(110.0) == QColor(240, 65, 85), "110 kV 为朱红");
    expect(SymbolColors::voltage(35.0) == QColor(255, 255, 0), "35 kV 为鲜黄");
    expect(SymbolColors::voltage(750.0) == QColor(250, 128, 10), "750 kV 为橙");
    expect(SymbolColors::voltage(110.0) != SymbolColors::voltage(10.0), "110 kV 与 10 kV 配色不同");
}

void checkGatedCreate()
{
    using arp::ui::PageRegistry;
    using arp::ui::PageSpec;
    using arp::ui::Role;
    using arp::ui::Session;
    PageRegistry registry;
    PageSpec open;
    open.id = QStringLiteral("realtime.six");
    open.menuGroup = QStringLiteral("监控");
    open.menuTitle = QStringLiteral("实时数据");
    open.requiredRole = Role::Anonymous;
    open.create = [](QWidget *parent) -> QWidget * { return new QWidget(parent); };
    PageSpec maintenance = open;
    maintenance.id = QStringLiteral("canvas.edit");
    maintenance.requiredRole = Role::Maintenance;
    registry.add(open);
    registry.add(maintenance);

    Session anonymous;
    QString error;
    expect(registry.visibleTo(anonymous).size() == 1, "匿名只看到匿名页");
    expect(registry.create(QStringLiteral("realtime.six"), anonymous, nullptr, &error) != nullptr,
           "匿名页可创建");
    expect(registry.create(QStringLiteral("canvas.edit"), anonymous, nullptr, &error) == nullptr
               && !error.isEmpty(), "匿名强行创建维护页被拒");
    expect(registry.create(QStringLiteral("no.such"), anonymous, nullptr, &error) == nullptr,
           "未知页面不创建");

    Session monitor;
    monitor.begin(QStringLiteral("监视"), Role::Monitor);
    expect(registry.visibleTo(monitor).size() == 1, "监视角色看不到维护页");
    expect(registry.create(QStringLiteral("canvas.edit"), monitor, nullptr, &error) == nullptr,
           "监视角色强行创建维护页被拒");

    Session maint;
    maint.begin(QStringLiteral("维护"), Role::Maintenance);
    expect(registry.visibleTo(maint).size() == 2, "维护角色看到全部页");
    QWidget *page = registry.create(QStringLiteral("canvas.edit"), maint, nullptr, &error);
    expect(page != nullptr, "维护角色可创建维护页");
    delete page;
}

void checkMetrics()
{
    const QFont font;
    const QFontMetrics metrics(font);
    expect(arp::ui::Metrics::rowHeight(metrics) == metrics.height() + 6, "行高 = 字高 + 6");
    expect(arp::ui::Metrics::gap() == 4, "间距为 4");
    expect(arp::ui::Metrics::bodyPointSize() == 10, "正文字号为 10pt");
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    checkPalette();
    checkStatusColors();
    checkSession();
    checkRegistry();
    checkMetrics();
    checkGatedCreate();
    checkSymbolColors();
    if (failures != 0) {
        return 1;
    }
    std::printf("arp_ui_palette_check: 通过\n");
    return 0;
}
