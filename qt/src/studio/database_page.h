#ifndef ARP_STUDIO_DATABASE_PAGE_H
#define ARP_STUDIO_DATABASE_PAGE_H

#include "store.h"

#include <QShowEvent>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class StudioStore;

bool saveDbConfigFile(const DbSettings& settings, const QString& path, QString* error);
bool loadDbConfigFile(const QString& path, DbSettings* settings, QString* message);

class DatabasePage : public QWidget {
    Q_OBJECT
public:
    explicit DatabasePage(StudioStore* store, QWidget* parent = nullptr);

    DbSettings settingsFromForm() const;
    void showSettings(const DbSettings& settings);
    bool saveFile(const QString& path, QString* error);
    bool loadFile(const QString& path, QString* message);
    void refreshEnv();
    void setWritable(bool writable);

private slots:
    void onDriver(int index);
    void onSave();
    void onLoad();

private:
    void showEvent(QShowEvent* event) override;

    StudioStore* m_store;
    QComboBox* m_driver;
    QLineEdit* m_library;
    QLineEdit* m_host;
    QLineEdit* m_port;
    QLineEdit* m_database;
    QLineEdit* m_user;
    QLabel* m_envState;
    QPushButton* m_save;
    QPushButton* m_load;
    bool m_writable;
};

#endif
