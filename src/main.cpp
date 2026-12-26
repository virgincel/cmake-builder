#include "gui/MainWindow.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("CMake Builder");
    QApplication::setApplicationVersion(APP_VERSION);

    gui::MainWindow window;
    window.show();
    // Optional: cmake-builder <project folder>
    if (app.arguments().size() > 1)
        window.openFolder(app.arguments().at(1));
    return app.exec();
}
