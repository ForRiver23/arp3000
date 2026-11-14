#ifndef ARP_CLIENT_ALARM_SETTINGS_DIALOG_H
#define ARP_CLIENT_ALARM_SETTINGS_DIALOG_H

#include "alarm_sound.h"

#include <QDialog>
#include <QList>

class QCheckBox;
class QLineEdit;
class QSpinBox;

namespace arp {
namespace client {

/* 告警窗「设置」：每一级的响不响、声音文件、响几遍、是否自动弹出告警窗。模态，确定后写本机的 ini。
 */
class AlarmSettingsDialog : public QDialog {
    Q_OBJECT
public:
    AlarmSettingsDialog(const AlarmSoundSettings &settings, QWidget *parent = nullptr);
    AlarmSoundSettings settings() const;

private:
    struct Row {
        SoundLevel level;
        QCheckBox *sound;
        QLineEdit *file;
        QSpinBox *repeat;
        QCheckBox *popup;
    };

    AlarmSoundSettings m_settings;
    QList<Row> m_rows;
};

}  // namespace client
}  // namespace arp

#endif
