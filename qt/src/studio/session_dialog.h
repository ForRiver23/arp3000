#ifndef ARP_STUDIO_SESSION_DIALOG_H
#define ARP_STUDIO_SESSION_DIALOG_H

#include <QDialog>
#include <QSize>

class QComboBox;
class QLabel;
class QLineEdit;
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

private slots:
    void onSubmit();
    void onUserChanged();

private:
    void refreshState();

    StudioStore* m_store;
    QComboBox* m_user;
    QLineEdit* m_password;
    QLabel* m_state;
};

#endif
