#include "alarm_settings_dialog.h"

#include "arp/ui/metrics.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

namespace arp {
namespace client {

AlarmSettingsDialog::AlarmSettingsDialog(const AlarmSoundSettings &settings, QWidget *parent)
    : QDialog(parent), m_settings(settings), m_volumeSlider(nullptr), m_volumeLabel(nullptr) {
    setObjectName(QStringLiteral("alarm.settings"));
    setWindowTitle(tr("告警声音与弹出"));
    setModal(true);
    const int gap = arp::ui::Metrics::gap();
    QGridLayout *grid = new QGridLayout;
    grid->setHorizontalSpacing(gap * 3);
    grid->setVerticalSpacing(gap * 2);
    const QStringList headers = QStringList() << tr("级别") << tr("响声") << tr("响几遍")
                                              << tr("声音文件") << QString() << tr("自动弹出");
    for (int c = 0; c < headers.size(); ++c) {
        QLabel *head = new QLabel(headers.at(c), this);
        arp::ui::TextRoles::apply(head, arp::ui::TextRole::Title);
        grid->addWidget(head, 0, c);
    }
    const QList<SoundLevel> levels = AlarmSoundSettings::levels();
    for (int i = 0; i < levels.size(); ++i) {
        const LevelSetting setting = settings.level(levels.at(i));
        Row row;
        row.level = levels.at(i);
        row.sound = new QCheckBox(this);
        row.sound->setChecked(setting.sound);
        row.repeat = new QSpinBox(this);
        row.repeat->setRange(0, 20);
        row.repeat->setSpecialValueText(tr("一直响到确认"));
        row.repeat->setSuffix(tr(" 遍"));
        row.repeat->setValue(setting.repeat);
        row.file = new QLineEdit(setting.file, this);
        row.file->setPlaceholderText(tr("内置提示音"));
        // 放得下一个常见的路径；宽度按字体量，不写死像素。
        row.file->setMinimumWidth(row.file->fontMetrics().averageCharWidth() * 32);
        row.popup = new QCheckBox(this);
        row.popup->setChecked(setting.popup);
        QPushButton *browse = new QPushButton(tr("选择…"), this);
        const QString key = arp::soundplay::soundLevelKey(row.level);
        row.sound->setObjectName(QStringLiteral("alarm.settings.sound.") + key);
        row.repeat->setObjectName(QStringLiteral("alarm.settings.repeat.") + key);
        row.file->setObjectName(QStringLiteral("alarm.settings.file.") + key);
        row.popup->setObjectName(QStringLiteral("alarm.settings.popup.") + key);
        grid->addWidget(new QLabel(soundLevelTitle(row.level), this), i + 1, 0);
        grid->addWidget(row.sound, i + 1, 1);
        grid->addWidget(row.repeat, i + 1, 2);
        grid->addWidget(row.file, i + 1, 3);
        grid->addWidget(browse, i + 1, 4);
        grid->addWidget(row.popup, i + 1, 5);
        QLineEdit *file = row.file;
        connect(browse, &QPushButton::clicked, this, [this, file]() {
            const QString path = QFileDialog::getOpenFileName(this, tr("选择声音文件"),
                                                              file->text(), tr("声音文件 (*.wav)"));
            if (!path.isEmpty()) {
                file->setText(path);
            }
        });
        QSpinBox *repeat = row.repeat;
        QLineEdit *edit = row.file;
        connect(row.sound, &QCheckBox::toggled, this, [repeat, edit, browse](bool on) {
            repeat->setEnabled(on);
            edit->setEnabled(on);
            browse->setEnabled(on);
        });
        repeat->setEnabled(setting.sound);
        edit->setEnabled(setting.sound);
        browse->setEnabled(setting.sound);
        m_rows.append(row);
    }
    grid->setColumnStretch(3, 1);

    // 告警音量调节与试听（接入系统音频后在界面与系统音量合成器均可调）。
    QHBoxLayout *volRow = new QHBoxLayout;
    volRow->setSpacing(gap * 2);
    QLabel *volTitle = new QLabel(tr("告警音量："), this);
    arp::ui::TextRoles::apply(volTitle, arp::ui::TextRole::Title);
    m_volumeSlider = new QSlider(Qt::Horizontal, this);
    m_volumeSlider->setObjectName(QStringLiteral("alarm.settings.volume"));
    m_volumeSlider->setRange(0, 100);
    m_volumeSlider->setSingleStep(5);
    m_volumeSlider->setPageStep(10);
    m_volumeSlider->setValue(settings.volume());
    m_volumeLabel = new QLabel(QStringLiteral("%1%").arg(settings.volume()), this);
    m_volumeLabel->setObjectName(QStringLiteral("alarm.settings.volumeLabel"));
    m_volumeLabel->setMinimumWidth(m_volumeLabel->fontMetrics().horizontalAdvance(QStringLiteral("100%")) + gap);
    m_volumeLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    QPushButton *testBtn = new QPushButton(tr("试听"), this);
    testBtn->setObjectName(QStringLiteral("alarm.settings.test"));
    connect(m_volumeSlider, &QSlider::valueChanged, this, [this](int value) {
        m_volumeLabel->setText(QStringLiteral("%1%").arg(value));
        emit volumePreviewRequested(value);
    });
    connect(testBtn, &QPushButton::clicked, this, [this]() {
        emit testSoundRequested(m_volumeSlider->value());
    });
    volRow->addWidget(volTitle);
    volRow->addWidget(m_volumeSlider, 1);
    volRow->addWidget(m_volumeLabel);
    volRow->addWidget(testBtn);

    arp::ui::WrapLabel *hint =
        new arp::ui::WrapLabel(tr("确认告警（在告警窗确认，或点画面上的图元确认）后停止闪烁和响声。"
                                  "多级告警同时存在时按最高一级响；告警音量支持界面与系统音量合成器调节。"
                                  "设置只存在本机。"),
                               this);
    arp::ui::TextRoles::apply(hint, arp::ui::TextRole::Hint);
    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    root->setSpacing(gap * 3);
    root->addLayout(grid);
    root->addLayout(volRow);
    root->addWidget(hint);
    root->addWidget(buttons);
}

AlarmSoundSettings AlarmSettingsDialog::settings() const {
    AlarmSoundSettings result = m_settings;
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row &row = m_rows.at(i);
        LevelSetting setting;
        setting.sound = row.sound->isChecked();
        setting.file = row.file->text().trimmed();
        setting.repeat = row.repeat->value();
        setting.popup = row.popup->isChecked();
        result.setLevel(row.level, setting);
    }
    if (m_volumeSlider != nullptr) {
        result.setVolume(m_volumeSlider->value());
    }
    return result;
}

}  // namespace client
}  // namespace arp
