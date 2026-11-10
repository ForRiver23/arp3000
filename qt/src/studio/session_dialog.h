#ifndef ARP_STUDIO_SESSION_DIALOG_H
#define ARP_STUDIO_SESSION_DIALOG_H

#include <QDialog>
#include <QSize>

class QComboBox;
class QLabel;
class QLineEdit;
namespace arp {
namespace studio {

class StudioStore;

class SessionDialog : public QDialog {
    Q_OBJECT
public:
    SessionDialog(StudioStore* store, QWidget* parent = nullptr);

    QString personName() const;
    QString password() const;
    void reload();
    void clearSecret();
    QSize sizeHint() const override;

signals:
    void loginRequested();

protected:
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private slots:
    void onSubmit();
    void onUserChanged();

private:
    void retranslate();
    void fitToContents();
    void refreshState();
    int labelColumnWidth() const;

    StudioStore* m_store;
    QLabel* m_hint;
    QLabel* m_userLabel;
    QLabel* m_passwordLabel;
    QLabel* m_stateLabel;
    QComboBox* m_user;
    QLineEdit* m_password;
    QLabel* m_state;
};


}  // namespace studio
}  // namespace arp

#endif
