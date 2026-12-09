#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include "mainwindow.h"
#include "version.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("Tagsmith");
    app.setOrganizationName("Tagsmith");
    app.setApplicationVersion(TAGSMITH_VERSION_STRING);
    app.setDesktopFileName("tagsmith");
    app.setWindowIcon(QIcon(":/icons/tagsmith.svg"));

    QCommandLineParser parser;
    parser.setApplicationDescription("Tagsmith — Standalone Linux Music Tag Editor & Organizer");
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("paths", "Audio files or folders to open.", "[paths...]");
    parser.process(app);

    MainWindow window(parser.positionalArguments());
    window.show();

    return app.exec();
}
