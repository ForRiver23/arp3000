#ifndef ARP_CLIENT_TICKET_PRINT_DIALOG_H
#define ARP_CLIENT_TICKET_PRINT_DIALOG_H

#include <QDialog>
#include <QString>

#include <memory>

class QPrinter;
class QPrintPreviewWidget;

namespace arp {
namespace ui {
class StatusLabel;
}

namespace client {

/*
 * 操作票「打印 / 导出票面…」（docs/ui/wf-client.md 第 3 节）：按 TicketFormatter 排好的票面真分页
 * 预览（QPrintPreviewWidget，同纸面一页一页），
 * 可以导出 HTML 或纯文本，或经 Qt 打印（含另存 PDF）。票面的 HTML 与文本由调用方给
 * （TicketStore::loadPrintTemplate、loadTicketTemplatePara 加
 * TicketFormatter::formatHtml、formatText）。
 */
class TicketPrintDialog : public QDialog {
    Q_OBJECT

public:
    enum class Format { Html, Text };

    TicketPrintDialog(const QString &title, const QString &html, const QString &text,
                      QWidget *parent = nullptr);
    ~TicketPrintDialog() override;

    /* 写到 path（UTF-8）；失败时 error 写明原因。 */
    bool exportTo(const QString &path, Format format, QString *error);
    /* 按票面 HTML 打到 printer 上（打印机或 PDF）。 */
    void printTo(QPrinter *printer) const;
    /* 另存为 PDF（自检、无打印机时用）。 */
    bool printToPdf(const QString &path, QString *error) const;
    QString message() const;
    /* 预览里的页数（排一遍预览再数），自检核对末页后没有多出空白页。 */
    int previewPageCount();

private:
    void exportWithDialog(Format format);
    void printWithDialog();

    QString m_title;
    QString m_html;
    QString m_text;
    // 预览用屏幕分辨率的打印机：排版同纸面，翻页快。
    std::unique_ptr<QPrinter> m_previewPrinter;
    QPrintPreviewWidget *m_preview;
    ui::StatusLabel *m_status;
};

}  // namespace client
}  // namespace arp

#endif
