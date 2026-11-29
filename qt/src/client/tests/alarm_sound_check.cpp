#include "alarm_model.h"
#include "alarm_settings_dialog.h"
#include "alarm_sound.h"
#include "alarm_window.h"

#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLineEdit>
#include <QPrinter>
#include <QSettings>
#include <QSpinBox>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>

namespace {

using arp::client::AlarmCategory;
using arp::client::AlarmEvent;
using arp::client::SoundLevel;
using arp::soundplay::SoundCommand;

QTextStream &errorStream() {
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

int failures = 0;

void expect(bool condition, const QString &what) {
    if (!condition) {
        errorStream() << QStringLiteral("arp_client_sound_check: 失败 ") << what
                      << QStringLiteral("\n");
        errorStream().flush();
        ++failures;
    }
}

/* 记下发出的声音命令（编码后的一行，不含换行）。 */
class RecordingSink : public arp::client::SoundSink {
public:
    void send(const SoundCommand &command) override {
        lines << QString::fromUtf8(command.encode()).trimmed();
    }
    QString takeAll() {
        const QString all = lines.join(QStringLiteral(" | "));
        lines.clear();
        return all;
    }

    QStringList lines;
};

AlarmEvent makeEvent(qint64 id, AlarmCategory category, qint64 signalId = 0) {
    AlarmEvent event;
    event.id = id;
    event.time = QDateTime::currentDateTime();
    event.text = QStringLiteral("自检告警 %1").arg(id);
    event.category = category;
    event.signalId = signalId;
    return event;
}

/* 一条一条进模型，再整批交给控制器（同任务栏的 deliverAlarms）。 */
void deliver(arp::client::AlarmModel *model, arp::client::AlarmSoundController *controller,
             const QList<AlarmEvent> &events) {
    for (int i = 0; i < events.size(); ++i) {
        model->addEvent(events.at(i));
    }
    controller->eventsArrived(events);
}

/* 分类 → 级别、闪不闪、缺省的响声次数和自动弹出（docs/ui/alarm-window.md 第 6 节的表）。 */
void checkMapping() {
    struct Row {
        AlarmCategory category;
        SoundLevel level;
        bool flash;
        bool sound;
        int repeat;
        bool popup;
    };
    const Row rows[] = {
        {AlarmCategory::Accident, SoundLevel::Accident, true, true, 0, true},
        {AlarmCategory::Forecast, SoundLevel::Forecast, true, true, 3, false},
        {AlarmCategory::OverLimit, SoundLevel::Forecast, true, true, 3, false},
        {AlarmCategory::Notice, SoundLevel::Notice, true, false, 0, false},
        {AlarmCategory::Cos, SoundLevel::Notice, true, false, 0, false},
        {AlarmCategory::Soe, SoundLevel::None, false, false, 0, false},
        {AlarmCategory::Operation, SoundLevel::None, false, false, 0, false},
        {AlarmCategory::Protection, SoundLevel::None, false, false, 0, false},
        {AlarmCategory::Vqc, SoundLevel::None, false, false, 0, false},
        {AlarmCategory::Wufang, SoundLevel::None, false, false, 0, false},
        {AlarmCategory::SystemComm, SoundLevel::None, false, false, 0, false},
    };
    const arp::client::AlarmSoundSettings settings;
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        const Row &row = rows[i];
        const QString name = arp::client::alarmCategoryTitle(row.category);
        expect(arp::client::soundLevelOf(row.category) == row.level,
               name + QStringLiteral(" 的级别"));
        expect(arp::client::flashes(row.category) == row.flash, name + QStringLiteral(" 闪不闪"));
        if (row.level == SoundLevel::None) {
            continue;
        }
        const arp::client::LevelSetting setting = settings.level(row.level);
        expect(setting.sound == row.sound && setting.repeat == row.repeat &&
                   setting.popup == row.popup,
               name + QStringLiteral(" 的缺省响声、次数、弹出"));
    }
}

/* 控制器：事故一直响到确认后停；事故响着时来预告不打断；预告响 3 遍、不弹；告知不响；
 * 已确认的不响；静音后不再发 play。 */
void checkController() {
    arp::client::AlarmModel model;
    arp::client::AlarmSoundSettings settings;
    RecordingSink sink;
    arp::client::AlarmSoundController controller(&model, &settings, &sink);
    int popups = 0;
    QObject::connect(&controller, &arp::client::AlarmSoundController::popupRequested,
                     [&popups]() { ++popups; });
    expect(sink.takeAll() == QStringLiteral("mute off | volume 80"),
           QStringLiteral("起来时先对齐静音与音量状态"));
    expect(!controller.wantsFlash() && !controller.wantsPopup(),
           QStringLiteral("没有告警时不闪不弹"));

    deliver(&model, &controller, QList<AlarmEvent>() << makeEvent(1, AlarmCategory::Accident, 4));
    expect(sink.takeAll() == QStringLiteral("play accident 0"), QStringLiteral("事故一直响到确认"));
    expect(popups == 1 && controller.wantsPopup() && controller.wantsFlash(),
           QStringLiteral("事故自动弹出、闪烁"));

    deliver(&model, &controller, QList<AlarmEvent>() << makeEvent(2, AlarmCategory::Forecast));
    expect(sink.lines.isEmpty() && controller.playingLevel() == SoundLevel::Accident,
           QStringLiteral("事故响着时来预告不打断：") + sink.takeAll());
    expect(popups == 1, QStringLiteral("预告不弹出"));

    const QList<qint64> acked = model.ackSignals(QList<qint64>() << 4);
    expect(acked == QList<qint64>() << 1, QStringLiteral("按遥信点确认事故"));
    expect(
        sink.takeAll() == QStringLiteral("stop") && controller.playingLevel() == SoundLevel::None,
        QStringLiteral("事故确认后停响"));
    expect(!controller.wantsPopup() && controller.wantsFlash(),
           QStringLiteral("事故确认后不再要弹出，预告还在闪"));

    deliver(&model, &controller, QList<AlarmEvent>() << makeEvent(3, AlarmCategory::OverLimit));
    expect(sink.takeAll() == QStringLiteral("play forecast 3"), QStringLiteral("越限响 3 遍"));
    model.setFilter(AlarmCategory::Forecast);
    model.ackAllVisible();
    expect(sink.lines.isEmpty(), QStringLiteral("越限还没确认时不停"));
    model.setFilter(AlarmCategory::OverLimit);
    model.ackAllVisible();
    expect(sink.takeAll() == QStringLiteral("stop"), QStringLiteral("预告、越限都确认后停响"));
    expect(!controller.wantsFlash(), QStringLiteral("全部确认后停闪"));

    deliver(&model, &controller,
            QList<AlarmEvent>() << makeEvent(4, AlarmCategory::Notice)
                                << makeEvent(5, AlarmCategory::Cos)
                                << makeEvent(6, AlarmCategory::Soe));
    expect(sink.lines.isEmpty(), QStringLiteral("告知、变位、SOE 不响：") + sink.takeAll());
    expect(controller.wantsFlash(), QStringLiteral("告知、变位闪烁"));

    AlarmEvent old = makeEvent(7, AlarmCategory::Accident);
    old.acked = true;
    deliver(&model, &controller, QList<AlarmEvent>() << old);
    expect(sink.lines.isEmpty() && popups == 1, QStringLiteral("已确认的事故不响不弹"));

    /* 多级同时来按最高一级响。 */
    deliver(&model, &controller,
            QList<AlarmEvent>() << makeEvent(8, AlarmCategory::Forecast)
                                << makeEvent(9, AlarmCategory::Accident));
    expect(sink.takeAll() == QStringLiteral("play accident 0"), QStringLiteral("多级按最高级响"));

    controller.setMuted(true);
    expect(sink.takeAll() == QStringLiteral("mute on") && settings.muted(),
           QStringLiteral("静音发 mute on 并记进设置"));
    deliver(&model, &controller, QList<AlarmEvent>() << makeEvent(10, AlarmCategory::Accident));
    expect(sink.lines.isEmpty() && popups == 3, QStringLiteral("静音时不响，弹出照常"));
    controller.setMuted(false);
    expect(sink.takeAll() == QStringLiteral("mute off"), QStringLiteral("取消静音"));

    controller.setVolume(45);
    expect(sink.takeAll() == QStringLiteral("volume 45") && settings.volume() == 45,
           QStringLiteral("调音量发 volume 并记进设置"));

    /* 换了去处后先对齐静音与音量状态。 */
    RecordingSink other;
    controller.setSink(&other);
    expect(other.takeAll() == QStringLiteral("mute off | volume 45"),
           QStringLiteral("换去处时发静音与音量状态"));

    /* 声音文件和次数按设置发。 */
    arp::client::LevelSetting forecast = settings.level(SoundLevel::Forecast);
    forecast.repeat = 5;
    forecast.file = QStringLiteral("forecast.wav");
    settings.setLevel(SoundLevel::Forecast, forecast);
    model.setFilter(AlarmCategory::Overview);
    model.ackAllVisible();
    other.lines.clear();
    deliver(&model, &controller, QList<AlarmEvent>() << makeEvent(11, AlarmCategory::Forecast));
    expect(other.takeAll() == QStringLiteral("play forecast 5 forecast.wav"),
           QStringLiteral("按设置的次数和文件响"));
}

/* 设置存本机 ini：往返一致；文件不存在时是缺省值；坏的次数按缺省。 */
void checkSettingsFile(const QTemporaryDir &dir) {
    const QString path = dir.filePath(QStringLiteral("conf/alarm_sound.ini"));
    arp::client::AlarmSoundSettings missing;
    expect(missing.load(path) && missing.level(SoundLevel::Accident).popup && !missing.muted(),
           QStringLiteral("没有设置文件时用缺省值"));

    arp::client::AlarmSoundSettings settings;
    arp::client::LevelSetting notice;
    notice.sound = true;
    notice.repeat = 2;
    notice.file = QStringLiteral("告知.wav");
    notice.popup = true;
    settings.setLevel(SoundLevel::Notice, notice);
    settings.setMuted(true);
    settings.setVolume(65);
    QString error;
    expect(settings.save(path, &error), QStringLiteral("存设置：") + error);

    arp::client::AlarmSoundSettings loaded;
    expect(loaded.load(path), QStringLiteral("读设置"));
    const arp::client::LevelSetting back = loaded.level(SoundLevel::Notice);
    expect(
        back.sound && back.repeat == 2 && back.file == notice.file && back.popup && loaded.muted() &&
            loaded.volume() == 65,
        QStringLiteral("设置往返不一致"));
    expect(loaded.level(SoundLevel::Accident).repeat == 0 &&
               loaded.level(SoundLevel::Forecast).repeat == 3,
           QStringLiteral("没改的级别保持缺省"));

    QSettings broken(path, QSettings::IniFormat);
    broken.setValue(QStringLiteral("forecast/repeat"), QStringLiteral("多次"));
    broken.sync();
    arp::client::AlarmSoundSettings fallback;
    fallback.load(path);
    expect(fallback.level(SoundLevel::Forecast).repeat == 3, QStringLiteral("坏的次数按缺省"));
}

/* 设置窗：按设置填好；改了控件后 settings() 带出改动；模态。 */
void checkSettingsDialog() {
    arp::client::AlarmSoundSettings settings;
    arp::client::AlarmSettingsDialog dialog(settings);
    expect(dialog.isModal(), QStringLiteral("设置窗是模态的"));
    QSpinBox *repeat =
        dialog.findChild<QSpinBox *>(QStringLiteral("alarm.settings.repeat.forecast"));
    QCheckBox *popup =
        dialog.findChild<QCheckBox *>(QStringLiteral("alarm.settings.popup.forecast"));
    QCheckBox *sound = dialog.findChild<QCheckBox *>(QStringLiteral("alarm.settings.sound.notice"));
    QLineEdit *file = dialog.findChild<QLineEdit *>(QStringLiteral("alarm.settings.file.notice"));
    if (repeat == nullptr || popup == nullptr || sound == nullptr || file == nullptr) {
        expect(false, QStringLiteral("设置窗缺控件"));
        return;
    }
    expect(repeat->value() == 3 && !popup->isChecked() && !sound->isChecked() && !file->isEnabled(),
           QStringLiteral("设置窗没按缺省值填"));
    repeat->setValue(6);
    popup->setChecked(true);
    sound->setChecked(true);
    expect(file->isEnabled(), QStringLiteral("勾上响声后声音文件可填"));
    file->setText(QStringLiteral("  notice.wav  "));
    const arp::client::AlarmSoundSettings result = dialog.settings();
    expect(result.level(SoundLevel::Forecast).repeat == 6 &&
               result.level(SoundLevel::Forecast).popup && result.level(SoundLevel::Notice).sound &&
               result.level(SoundLevel::Notice).file == QStringLiteral("notice.wav"),
           QStringLiteral("设置窗的改动没有带出"));
}

/* 告警窗：打印到 PDF 非空，内容是当前分类的列表；会闪的分类页签的灯随相位亮灭，其余常亮。 */
void checkWindow(const QTemporaryDir &dir) {
    arp::client::AlarmWindow window;
    window.model()->setFilter(AlarmCategory::Accident);
    const QString html = window.printHtml();
    expect(html.contains(arp::client::alarmCategoryTitle(AlarmCategory::Accident)) &&
               html.contains(QStringLiteral("事故跳闸")) &&
               !html.contains(QStringLiteral("越上限")),
           QStringLiteral("打印内容不是当前分类的列表"));
    const QString pdf = dir.filePath(QStringLiteral("alarm.pdf"));
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(pdf);
    window.printTo(&printer);
    expect(QFileInfo(pdf).size() > 1000, QStringLiteral("打印到 PDF 是空的"));

    window.setFlashPhase(false);
    QList<arp::client::AlarmCategoryTab *> tabs =
        window.findChildren<arp::client::AlarmCategoryTab *>();
    for (int i = 0; i < tabs.size(); ++i) {
        const AlarmCategory category = tabs.at(i)->category();
        const bool dark = category == AlarmCategory::Accident ||
                          category == AlarmCategory::OverLimit || category == AlarmCategory::Cos ||
                          category == AlarmCategory::Overview;
        expect(tabs.at(i)->lampLit() != dark,
               QStringLiteral("暗相时页签的灯不对：") + tabs.at(i)->text());
    }
    window.setFlashPhase(true);
    for (int i = 0; i < tabs.size(); ++i) {
        expect(tabs.at(i)->lampLit(), QStringLiteral("亮相时页签的灯不亮：") + tabs.at(i)->text());
    }
}

}  // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const QStringList args = app.arguments();
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    if (args.contains(QStringLiteral("--help"))) {
        out << QStringLiteral(
            "用法：arp_client_sound_check [--snap <目录>]\n"
            "核对告警分级的闪烁、响声、自动弹出，设置的存取与设置窗，告警打印。\n"
            "  --snap <目录>  另把设置窗截图存为 <目录>/alarm-settings.png\n");
        return 0;
    }
    if (args.contains(QStringLiteral("--version"))) {
        out << QStringLiteral("arp_client_sound_check 1.0\n");
        return 0;
    }
    QTemporaryDir dir;
    expect(dir.isValid(), QStringLiteral("临时目录"));
    checkMapping();
    checkController();
    checkSettingsFile(dir);
    checkSettingsDialog();
    checkWindow(dir);
    const int snapAt = args.indexOf(QStringLiteral("--snap"));
    if (snapAt > 0 && snapAt + 1 < args.size()) {
        arp::client::AlarmSettingsDialog dialog((arp::client::AlarmSoundSettings()));
        dialog.setAttribute(Qt::WA_DontShowOnScreen, true);
        dialog.show();
        app.processEvents();
        const QString file =
            QDir(args.at(snapAt + 1)).filePath(QStringLiteral("alarm-settings.png"));
        expect(dialog.grab().save(file, "PNG"), QStringLiteral("存不了截图：") + file);
    }
    if (failures > 0) {
        errorStream() << QStringLiteral("arp_client_sound_check: %1 项失败\n").arg(failures);
        return 1;
    }
    out << QStringLiteral("arp_client_sound_check: 告警分级、声音、设置、打印检查通过\n");
    return 0;
}
