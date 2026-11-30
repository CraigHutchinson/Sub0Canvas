#include "desktop_viewer.hpp"

#include <QApplication>
#include <QCommandLineParser>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Sub0Canvas"));
    app.setOrganizationName(QStringLiteral("Sub0Canvas"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Browse the files and blocks of a local Git revision."));
    parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("repository"), QStringLiteral("Local Git repository."), QStringLiteral("[repository]"));
    parser.addPositionalArgument(QStringLiteral("revision"), QStringLiteral("Commit or ref. Defaults to HEAD."), QStringLiteral("[revision]"));
    parser.process(app);
    const auto arguments = parser.positionalArguments();
    if (arguments.size() > 2) parser.showHelp(2);

    sub0canvas::desktop::applyStyle(app);
    sub0canvas::desktop::Viewer window;
    window.show();
    if (!arguments.isEmpty()) window.openRepository(arguments.front(), arguments.value(1, QStringLiteral("HEAD")));
    return app.exec();
}
