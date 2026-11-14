#ifndef ARP_WF_SIMULATED_FRAME_H
#define ARP_WF_SIMULATED_FRAME_H

#include "arp/wf/device_driver.h"

#include <QByteArray>
#include <QList>

namespace arp {
namespace wf {
namespace simulated_frame {

// 模拟五防机的报文（模拟专用，不是任何厂家的五防规约）。一行一帧，ASCII，以 LF 结尾，
// 字段以空格分隔：
//   请求  ARPWFSIM/1 REQ <序号> <EQUIPID> <YXID> <CTRLSIGNALID> <OPERTYPE> <R|E> <WFEQUIPSN>
//   应答  ARPWFSIM/1 ANS <序号> <ALLOW|DENY> <原因编码> <提示文字>
// R 预演、E 执行。WFEQUIPSN 与提示文字是 UTF-8 的百分号编码，空串写成 -。

QByteArray encodeRequest(const DeviceRequest &request);
QByteArray encodeAnswer(const DeviceAnswer &answer);
// 不是本格式的行返回假。
bool decodeRequest(const QByteArray &line, DeviceRequest *out);
bool decodeAnswer(const QByteArray &line, DeviceAnswer *out);

// 从收到的字节里取出完整的行（不含 LF），剩下的留在 buffer 里。行太长（超过 4096 字节）时丢弃缓存。
QList<QByteArray> takeLines(QByteArray *buffer, const QByteArray &received);

}  // namespace simulated_frame
}  // namespace wf
}  // namespace arp

#endif
