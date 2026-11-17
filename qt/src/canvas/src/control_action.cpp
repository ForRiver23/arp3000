#include "arp/canvas/control_action.h"

#include "arp/canvas/canvas_scene_data.h"

#include <QCoreApplication>

namespace arp {
namespace canvas {

namespace {

QString trAction(const char *text) {
    return QCoreApplication::translate("arp::canvas::ControlAction", text);
}

}  // namespace

QList<SystemFunction> systemFunctions() {
    return QList<SystemFunction>()
           << SystemFunction::SystemTime << SystemFunction::ControlNature
           << SystemFunction::StationReset << SystemFunction::AccidentSoundTest
           << SystemFunction::AlarmSoundTest << SystemFunction::Silence
           << SystemFunction::PictureClearFlash << SystemFunction::StationClearFlash;
}

QString systemFunctionTitle(SystemFunction function) {
    switch (function) {
        case SystemFunction::SystemTime:
            return trAction("系统时间");
        case SystemFunction::ControlNature:
            return trAction("遥控性质");
        case SystemFunction::StationReset:
            return trAction("全站总复归");
        case SystemFunction::AccidentSoundTest:
            return trAction("事故试音");
        case SystemFunction::AlarmSoundTest:
            return trAction("报警试音");
        case SystemFunction::Silence:
            return trAction("清音");
        case SystemFunction::PictureClearFlash:
            return trAction("画面清闪");
        case SystemFunction::StationClearFlash:
            return trAction("全站清闪");
    }
    return QString();
}

QString controlLinkTitle(ControlLink link) {
    switch (link) {
        case ControlLink::None:
            return trAction("不连接");
        case ControlLink::Picture:
            return trAction("画面跳转");
        case ControlLink::System:
            return trAction("系统量");
    }
    return QString();
}

ControlLink controlLinkOf(const CanvasElement &element) {
    if (shapeKindOf(element) != QLatin1String("button")) {
        return ControlLink::None;
    }
    switch (element.style.linkType) {
        case 1:
            return ControlLink::Picture;
        case 2:
            return ControlLink::System;
        default:
            break;
    }
    // 没设类型、但设了跳转画面的按钮（第 17 版以前的画面）照旧是画面跳转。
    return element.style.targetPicId > 0 ? ControlLink::Picture : ControlLink::None;
}

SystemFunction systemFunctionOf(const CanvasElement &element) {
    const int value = element.style.systemFunction;
    if (value < 0 || value > static_cast<int>(SystemFunction::StationClearFlash)) {
        return SystemFunction::SystemTime;
    }
    return static_cast<SystemFunction>(value);
}

bool systemFunctionShowsText(SystemFunction function) {
    return function == SystemFunction::SystemTime || function == SystemFunction::ControlNature;
}

}  // namespace canvas
}  // namespace arp
