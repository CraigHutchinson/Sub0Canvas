#include "desktop_viewer.hpp"

#include <QTextDocumentFragment>
#include <QTimer>
#include <QMenu>
#include <QClipboard>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

#include <iostream>

using namespace Qt::StringLiterals;

namespace {

bool waitFor(auto condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 5000) QTest::qWait(10);
    return condition();
}

QTreeWidgetItem* findItem(QTreeWidgetItem* parent, const QString& name)
{
    for (int row = 0; row < parent->childCount(); ++row) {
        auto* item = parent->child(row);
        if (item->text(0) == name) return item;
    }
    return nullptr;
}

bool writeFile(const QString& path, const QByteArray& contents)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

#define REQUIRE(expr) do { if (!(expr)) { std::cerr << "Desktop smoke failed: " << #expr << '\n'; return 1; } } while (false)

}  // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    sub0canvas::desktop::applyStyle(app);
    QTemporaryDir temporary;
    REQUIRE(temporary.isValid());
    const auto repo = temporary.path();
    const auto git = [&](const std::vector<std::string>& command) { return sub0canvas::app::runGit(repo.toStdString(), command); };
    REQUIRE(git({"init", "--quiet"}));
    REQUIRE(QDir(repo).mkdir(u"src"_s));
    REQUIRE(QDir(repo).mkdir(u"wide"_s));

    const auto code = "// caf\xC3\xA9\r\nnamespace shapes {\r\nint side() {\r\n    return 4;\r\n}\r\n}\r\n";
    REQUIRE(writeFile(repo + u"/src/shapes.cpp"_s, code));
    REQUIRE(writeFile(repo + u"/src/angles.cpp"_s, "int square() { return 90; }\n"));
    REQUIRE(writeFile(repo + u"/src/binary.bin"_s, QByteArray("a\0b", 3)));
    for (int file = 100; file <= 228; ++file)
        REQUIRE(writeFile(repo + u"/wide/"_s + QString::number(file), {}));
    REQUIRE(writeFile(repo + u"/src/geometry.py"_s,
                      "def outer(radius):\n"
                      "    \"\"\"Return the outer circumference.\"\"\"\n"
                      "    return 2 * 3.14159 * radius\n\n\n"
                      "def inner(radius, thickness):\n"
                      "    \"\"\"Return the inner circumference.\"\"\"\n"
                      "    return outer(radius - thickness)\n"));
#ifndef Q_OS_WIN
    REQUIRE(writeFile(repo + u"/src/<b>named.txt"_s, "text\n"));   // a name that Qt would take for markup
#endif
    REQUIRE(git({"add", "src", "wide"}));
    REQUIRE(git({"-c", "user.name=Test", "-c", "user.email=test@example.test", "commit", "--quiet", "-m", "first"}));

    sub0canvas::desktop::Viewer viewer;
    viewer.show();
    auto* files = viewer.findChild<QTreeWidget*>(u"Files"_s);
    auto* outline = viewer.findChild<QTreeWidget*>(u"Blocks"_s);
    auto* source = viewer.findChild<QPlainTextEdit*>(u"source"_s);
    auto* commit = viewer.findChild<QLabel*>(u"commit"_s);
    auto* revision = viewer.findChild<QLineEdit*>(u"revision"_s);
    REQUIRE(files && outline && source && commit && revision);
    auto root = [&] { return files->invisibleRootItem(); };

    viewer.openRepository(repo, u"missing-ref"_s);
    REQUIRE(waitFor([&] { return source->placeholderText().contains(u"unavailable"_s); }));
    REQUIRE(commit->text().isEmpty());
    revision->setText(u"HEAD"_s);
    QTest::keyClick(revision, Qt::Key_Return);
    REQUIRE(waitFor([&] { return findItem(root(), u"src"_s) && !commit->text().isEmpty(); }));
    const auto pinned = commit->toolTip();
    REQUIRE(pinned.startsWith(commit->text()));

    REQUIRE(writeFile(repo + u"/src/shapes.cpp"_s, "int side() { return 5; }\n"));
    REQUIRE(git({"add", "src/shapes.cpp"}));
    REQUIRE(git({"-c", "user.name=Test", "-c", "user.email=test@example.test", "commit", "--quiet", "-m", "second"}));

    auto* folder = findItem(root(), u"src"_s);
    REQUIRE(folder->childCount() == 0);
    files->setCurrentItem(folder);
    QTest::keyClick(files, Qt::Key_Right);
    REQUIRE(waitFor([&] { return findItem(folder, u"shapes.cpp"_s); }));
#ifndef Q_OS_WIN
    REQUIRE(waitFor([&] { return findItem(folder, u"<b>named.txt"_s); }));
    REQUIRE(QTextDocumentFragment::fromHtml(findItem(folder, u"<b>named.txt"_s)->toolTip(0)).toPlainText() == u"<b>named.txt"_s);
#endif
    files->setCurrentItem(findItem(folder, u"angles.cpp"_s));
    auto* shapes = findItem(folder, u"shapes.cpp"_s);
    files->setCurrentItem(shapes);
    REQUIRE(waitFor([&] { return source->toPlainText().contains(u"return 4"_s); }));
    REQUIRE(source->isReadOnly() && source->toPlainText().startsWith(u"// café\n"_s));
    REQUIRE(commit->toolTip() == pinned);
    REQUIRE(waitFor([&] { return outline->topLevelItemCount() > 0; }));
    auto* block = outline->topLevelItem(0);
    outline->setCurrentItem(block);
    REQUIRE(source->textCursor().blockNumber() == 2);
    REQUIRE(!source->extraSelections().isEmpty());
    QTest::keyClick(outline, Qt::Key_Right);
    REQUIRE(block->isExpanded() && block->childCount() > 0);
    outline->setCurrentItem(block->child(block->childCount() - 1));
    REQUIRE(source->textCursor().blockNumber() == 2);

    files->setCurrentItem(findItem(folder, u"geometry.py"_s));
    REQUIRE(waitFor([&] { return source->toPlainText().startsWith(u"def outer(radius)"_s); }));
    auto* outer = findItem(outline->invisibleRootItem(), u"outer"_s);
    REQUIRE(outer);
    outline->setCurrentItem(outer);
    QTest::keyClick(outline, Qt::Key_Right);
    auto* inner = findItem(outline->invisibleRootItem(), u"inner"_s);
    REQUIRE(inner && outer->isExpanded() && outer->childCount() == 1);
    outline->setFocus();
    outline->setCurrentItem(inner);
    REQUIRE(source->textCursor().blockNumber() == 5);

    // Right-click on a block copies its reference, with the commit the view is pinned to.
    QGuiApplication::clipboard()->clear();
    QTimer::singleShot(0, &viewer, [] {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            menu->actions().constFirst()->trigger();
            menu->close();
        }
    });
    emit outline->customContextMenuRequested(outline->visualItemRect(inner).center());
    const auto copied = QGuiApplication::clipboard()->text();
    REQUIRE(copied.startsWith(u"`"_s) && copied.contains(u"geometry.py#inner` (lines 6-8"_s) && copied.contains(u", rev "_s + pinned.left(12)));

    if (const auto screenshot = qEnvironmentVariable("SUB0CANVAS_DESKTOP_TEST_SCREENSHOT"); !screenshot.isEmpty())
        REQUIRE(viewer.grab().save(screenshot));
    viewer.resize(viewer.minimumSize());
    QApplication::processEvents();
    REQUIRE(files->width() >= 150 && source->width() >= 375 && outline->width() >= 150);
    REQUIRE(outline->columnWidth(0) > outline->columnWidth(1));
    if (const auto screenshot = qEnvironmentVariable("SUB0CANVAS_DESKTOP_TEST_COMPACT_SCREENSHOT"); !screenshot.isEmpty())
        REQUIRE(viewer.grab().save(screenshot));

    files->setCurrentItem(findItem(folder, u"binary.bin"_s));
    REQUIRE(waitFor([&] { return source->placeholderText().contains(u"Binary file"_s); }));

    auto* wide = findItem(root(), u"wide"_s);
    wide->setExpanded(true);
    REQUIRE(waitFor([&] { return wide->childCount() == 129 && findItem(wide, u"Load more…"_s); }));
    auto* more = findItem(wide, u"Load more…"_s);
    files->scrollToItem(more);
    QTest::mouseClick(files->viewport(), Qt::LeftButton, Qt::NoModifier, files->visualItemRect(more).center());
    REQUIRE(waitFor([&] { return findItem(wide, u"228"_s) && !findItem(wide, u"Load more…"_s); }));

    viewer.openRepository(repo, u"HEAD"_s);
    viewer.openRepository(repo, u"missing-ref"_s);
    viewer.openRepository(repo, u"HEAD"_s);
    REQUIRE(waitFor([&] { return findItem(root(), u"src"_s) && !commit->toolTip().isEmpty() && pinned != commit->toolTip(); }));
    findItem(root(), u"src"_s)->setExpanded(true);
    viewer.close();
    return 0;
}
