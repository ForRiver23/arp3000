#include "draw_style.h"
#include "quick_edit_window.h"
#include "sample_seed.h"

#include <QApplication>

#include <cstdio>
#include <memory>

int main(int argc, char** argv) {
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QApplication app(argc, argv);
    draw_style::apply(app);

    std::unique_ptr<arp_db::Session> session(arp_db::open_session());
    std::string seedError;
    const bool seeded = draw::seed_sample(*session, &seedError);
    QuickEditWindow window(*session);
    if (app.arguments().contains("--smoke")) {
        if (!seeded) {
            std::fprintf(stderr, "%s\n", seedError.c_str());
            return 1;
        }
        QString error;
        if (!window.smoke(&error)) {
            std::fprintf(stderr, "%s\n", error.toUtf8().constData());
            return 1;
        }
        std::printf("界面通过\n");
        return 0;
    }
    window.show();
    return app.exec();
}
