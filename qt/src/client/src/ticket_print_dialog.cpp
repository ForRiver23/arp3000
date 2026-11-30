#include "ticket_print_dialog.h"

#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/widgets.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QPrintDialog>
#include <QPrintPreviewWidget>
#include <QPrinter>
#include <QPushButton>
#include <QSaveFile>
#include <QTextDocument>
#include <QVBoxLayout>

namespace arp {
namespace client {

namespace {

/* 预览、打印用的票面：票面样式里的通用字体名 sans-serif 换成界面字体（Metrics::fontFamily，
 * 同告警打印）。Windows 上 Qt 对通用名没有固定的中文字体，换成界面字体后预览和纸面用同一种字；
 * 导出的文件不改。 */
QString printableHtml(const QString &html) {
    QString out = html;
    out.replace(QStringLiteral("font-family:sans-serif"),
                QStringLiteral("font-family:'%1'").arg(arp::ui::Metrics::fontFamily()));
    return out;
}

}  // namespace

TicketPrintDialog::TicketPrintDialog(const QString &title, const QString &html, const QString &text,
                                     QWidget *parent)
    : QDialog(parent),
      m_title(title),
      m_html(html),
      m_text(text),
      m_previewPrinter(new QPrinter(QPrinter::ScreenResolution)),
      m_preview(nullptr),
      m_status(new ui::StatusLabel(QString(), this)) {
    setObjectName(QStringLiteral("ticket.print"));
    setWindowTitle(tr("打印 / 导出票面"));
    const int gap = ui::Metrics::gap();
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    root->setSpacing(gap * 2);
    // 预览照打印的样子一页一页排（真分页，看得出翻页处和页数），整页宽铺满。
    m_previewPrinter->setDocName(m_title);
    m_preview = new QPrintPreviewWidget(m_previewPrinter.get(), this);
    m_preview->setObjectName(QStringLiteral("ticket.print.preview"));
    m_preview->setViewMode(QPrintPreviewWidget::SinglePageView);
    m_preview->setZoomMode(QPrintPreviewWidget::FitToWidth);
    connect(m_preview, &QPrintPreviewWidget::paintRequested, this,
            [this](QPrinter *printer) { printTo(printer); });
    root->addWidget(m_preview, 1);
    m_status->setObjectName(QStringLiteral("ticket.print.status"));
    m_status->setWordWrap(true);
    root->addWidget(m_status);
    QHBoxLayout *buttons = new QHBoxLayout();
    QPushButton *htmlButton =
        new ui::CommandButton(tr("导出 HTML…"), ui::CommandRole::Secondary, this);
    htmlButton->setObjectName(QStringLiteral("ticket.print.html"));
    QPushButton *plain = new ui::CommandButton(tr("导出文本…"), ui::CommandRole::Secondary, this);
    plain->setObjectName(QStringLiteral("ticket.print.text"));
    QPushButton *print = new ui::CommandButton(tr("打印…"), ui::CommandRole::Primary, this);
    print->setObjectName(QStringLiteral("ticket.print.print"));
    QPushButton *close = new ui::CommandButton(tr("关闭"), ui::CommandRole::Cancel, this);
    close->setObjectName(QStringLiteral("ticket.print.close"));
    buttons->addWidget(htmlButton);
    buttons->addWidget(plain);
    buttons->addStretch(1);
    buttons->addWidget(print);
    buttons->addWidget(close);
    root->addLayout(buttons);
    connect(htmlButton, &QPushButton::clicked, this, [this]() { exportWithDialog(Format::Html); });
    connect(plain, &QPushButton::clicked, this, [this]() { exportWithDialog(Format::Text); });
    connect(print, &QPushButton::clicked, this, [this]() { printWithDialog(); });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    const QFontMetrics metrics(font());
    resize(metrics.averageCharWidth() * 110, metrics.height() * 36);
}

// 预览控件先于打印机析构（子控件在 QDialog 析构里删，打印机在成员析构里删）。
TicketPrintDialog::~TicketPrintDialog() {
    delete m_preview;
    m_preview = nullptr;
}

bool TicketPrintDialog::exportTo(const QString &path, Format format, QString *error) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = tr("打不开 %1：%2").arg(QDir::toNativeSeparators(path), file.errorString());
        m_status->setText(*error);
        m_status->setTone(ui::StatusTone::Alarm);
        return false;
    }
    const QByteArray bytes = (format == Format::Html ? m_html : m_text).toUtf8();
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        *error = tr("写 %1 没有成功：%2").arg(QDir::toNativeSeparators(path), file.errorString());
        m_status->setText(*error);
        m_status->setTone(ui::StatusTone::Alarm);
        return false;
    }
    m_status->setText(tr("已导出到 %1").arg(QDir::toNativeSeparators(path)));
    m_status->setTone(ui::StatusTone::Normal);
    return true;
}

void TicketPrintDialog::printTo(QPrinter *printer) const {
    QTextDocument document;
    document.setDefaultFont(font());
    document.setHtml(printableHtml(m_html));
    document.print(printer);
}

bool TicketPrintDialog::printToPdf(const QString &path, QString *error) const {
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(path);
    printer.setDocName(m_title);
    printTo(&printer);
    if (!QFileInfo(path).exists() || QFileInfo(path).size() <= 0) {
        *error = tr("没有写出 PDF：%1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    return true;
}

QString TicketPrintDialog::message() const { return m_status->text(); }

int TicketPrintDialog::previewPageCount() {
    m_preview->updatePreview();
    return m_preview->pageCount();
}

void TicketPrintDialog::exportWithDialog(Format format) {
    const bool html = format == Format::Html;
    const QString suggested = m_title + (html ? QStringLiteral(".html") : QStringLiteral(".txt"));
    const QString path = QFileDialog::getSaveFileName(
        this, html ? tr("导出 HTML 票面") : tr("导出文本票面"), suggested,
        html ? tr("HTML 文件 (*.html *.htm)") : tr("文本文件 (*.txt)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    exportTo(path, format, &error);
}

void TicketPrintDialog::printWithDialog() {
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(m_title);
    QPrintDialog dialog(&printer, this);
    dialog.setWindowTitle(tr("打印操作票"));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    printTo(&printer);
    m_status->setText(tr("已送打印"));
    m_status->setTone(ui::StatusTone::Normal);
}

}  // namespace client
}  // namespace arp
