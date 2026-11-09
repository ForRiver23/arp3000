#ifndef ARP_STUDIO_MESSAGE_PAGE_H
#define ARP_STUDIO_MESSAGE_PAGE_H

#include <QWidget>

class MessageModel;
class StudioStore;

class MessagePage : public QWidget {
    Q_OBJECT
public:
    explicit MessagePage(StudioStore* store, QWidget* parent = nullptr);
    MessageModel* model() const;

private slots:
    void onStoreChanged();

private:
    MessageModel* m_model;
};

#endif
