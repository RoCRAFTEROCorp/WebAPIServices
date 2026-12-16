#include "gui/studio_window.hpp"

#include <QApplication>
#include <QMessageBox>
#include <QPalette>

int main(int argc, char** argv) {
    QApplication application(argc, argv);
    QCoreApplication::setApplicationName("AltoriaPlay Studio");
    QCoreApplication::setOrganizationName("AltoriaPlay");
    QCoreApplication::setApplicationVersion("2.0");

    altoria::gui::StudioWindow window;
    window.show();
    return application.exec();
}
