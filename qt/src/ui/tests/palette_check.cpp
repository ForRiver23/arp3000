#include "arp/ui/metrics.h"
#include "arp/ui/page_registry.h"
#include "arp/ui/palette.h"
#include "arp/ui/session.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"

#include <QApplication>
#include <QFontMetrics>
#include <QString>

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
    const double levels[] = {1000.0, 500.0, 220.0, 110.0, 66.0, 35.0, 10.0, 0.4};
    for (int i = 0; i < 8; ++i) {
        expect(SymbolColors::hasVoltage(levels[i]), "电压等级有配色");
    }
    expect(!SymbolColors::hasVoltage(330.0), "表外电压等级无配色");
    expect(SymbolColors::voltage(110.0) != SymbolColors::voltage(10.0), "110 kV 与 10 kV 配色不同");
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
    checkSymbolColors();
    if (failures != 0) {
        return 1;
    }
    std::printf("arp_ui_palette_check: 通过\n");
    return 0;
}
