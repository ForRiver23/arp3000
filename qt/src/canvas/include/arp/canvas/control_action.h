#ifndef ARP_CANVAS_CONTROL_ACTION_H
#define ARP_CANVAS_CONTROL_ACTION_H

#include "arp/canvas/export.h"

#include <QList>
#include <QString>

namespace arp {
namespace canvas {

struct CanvasElement;

/*
 * 控件（画面上的按钮）的动态数据连接，照 NS3000「动态数据连接」窗（用户 2026-11-17 截图）：
 * 类型是不连接、画面跳转或系统量；系统量的参数是下面八项之一。值按整数存在画面内容的图元样式里
 * （ShapeStyle::linkType、systemFunction，格式版本 17），不对应数据库列。
 */
enum class ControlLink { None = 0, Picture = 1, System = 2 };

enum class SystemFunction {
    SystemTime = 0,  // 系统时间：控件上显示当前时刻
    ControlNature = 1,  // 遥控性质：控件上显示本机遥控的方式（操作人加监护人）
    StationReset = 2,       // 全站总复归：全部告警确认、全部变位确认、停响
    AccidentSoundTest = 3,  // 事故试音：事故声响一遍
    AlarmSoundTest = 4,     // 报警试音：预告声响一遍
    Silence = 5,            // 清音：停下正在响的声音，不改静音设置
    PictureClearFlash = 6,  // 画面清闪：本画面的变位全部确认
    StationClearFlash = 7,  // 全站清闪：全站的变位全部确认（变位告警一并确认）
};

ARP_CANVAS_EXPORT QList<SystemFunction> systemFunctions();
ARP_CANVAS_EXPORT QString systemFunctionTitle(SystemFunction function);
ARP_CANVAS_EXPORT QString controlLinkTitle(ControlLink link);

/* 图元的连接类型和系统量；不是控件（按钮）时是不连接。没设类型、但设了跳转画面的是画面跳转。 */
ARP_CANVAS_EXPORT ControlLink controlLinkOf(const CanvasElement &element);
ARP_CANVAS_EXPORT SystemFunction systemFunctionOf(const CanvasElement &element);
/* 只显示、点了没有动作的系统量（系统时间、遥控性质）。 */
ARP_CANVAS_EXPORT bool systemFunctionShowsText(SystemFunction function);

}  // namespace canvas
}  // namespace arp

#endif
