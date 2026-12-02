// Local-only Qt widget paint benchmark. Drive the same tree and source controls as the desktop viewer.
#include "desktop_viewer.hpp"

#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPlainTextEdit>
#include <QTest>
#include <QTreeWidget>

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {

constexpr int kKind = Qt::UserRole + 1;
constexpr int kFolder = 1, kPage = 2;

double ms(const QElapsedTimer& elapsed)
{
    return static_cast<double>(elapsed.nsecsElapsed()) / 1e6;
}

void waitFor(auto condition)
{
    QElapsedTimer elapsed;
    elapsed.start();
    while (!condition()) {
        if (elapsed.elapsed() > 5000) throw std::runtime_error("Timed out waiting for the desktop view");
        QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
        QThread::usleep(50);
    }
}

class Walk
{
public:
    explicit Walk(sub0canvas::desktop::Viewer& viewer)
        : viewer_(viewer), files_(viewer.findChild<QTreeWidget*>("Files")), outline_(viewer.findChild<QTreeWidget*>("Blocks")),
          source_(viewer.findChild<QPlainTextEdit*>("source")), path_(viewer.findChild<QLabel*>("filePath"))
    {
        if (!files_ || !outline_ || !source_ || !path_) throw std::runtime_error("Missing desktop controls");
    }

    QJsonObject run(const QString& repo, const QString& revision)
    {
        QElapsedTimer elapsed;
        elapsed.start();
        viewer_.openRepository(repo, revision);
        waitFor([this] { return files_->topLevelItemCount() > 0; });
        files_->viewport()->repaint();
        const auto rootPaint = ms(elapsed);
        elapsed.restart();
        folder(files_->invisibleRootItem());
        return {{"frontend", "native"}, {"paintBoundary", "Qt widget repaint"}, {"elapsedMs", ms(elapsed)},
                {"rootPaint", rootPaint}, {"files", filesSeen_}, {"folders", foldersSeen_},
                {"folderPaint", folderPaint_}, {"filePaint", filePaint_}, {"blockPaint", blockPaint_}};
    }

private:
    void folder(QTreeWidgetItem* parent)
    {
        // Finish pages before descending, just as the Web Git viewer does.
        while (parent->childCount() > 0) {
            auto* more = parent->child(parent->childCount() - 1);
            if (more->data(0, kKind).toInt() != kPage) break;
            const auto count = parent->childCount();
            files_->setCurrentItem(more);
            QTest::keyClick(files_, Qt::Key_Return);
            waitFor([parent, more, count] {
                return parent->childCount() != count || parent->child(parent->childCount() - 1) != more;
            });
        }
        std::vector<QTreeWidgetItem*> children;
        const auto isFolder = [](const QTreeWidgetItem* item) { return item->data(0, kKind).toInt() == kFolder; };
        for (int row = 0; row < parent->childCount(); ++row) children.push_back(parent->child(row));
        std::ranges::stable_partition(children, isFolder);
        for (auto* item : children) {
            const auto path = QString::fromUtf8(item->data(0, Qt::UserRole).toByteArray());
            if (isFolder(item)) {
                QElapsedTimer elapsed;
                elapsed.start();
                files_->scrollToItem(item);
                item->setExpanded(true);
                waitFor([item] { return item->childCount() > 0; });
                files_->viewport()->repaint();
                folderPaint_.append(ms(elapsed));
                foldersSeen_.append(path);
                folder(item);
            } else {
                file(item, path);
            }
        }
    }

    void file(QTreeWidgetItem* item, const QString& path)
    {
        QElapsedTimer elapsed;
        elapsed.start();
        files_->setCurrentItem(item);
        waitFor([this, &path] { return path_->text() == path && source_->placeholderText() != QStringLiteral("Loading source…"); });
        files_->viewport()->repaint();
        source_->viewport()->repaint();
        outline_->viewport()->repaint();
        filePaint_.append(ms(elapsed));
        filesSeen_.append(path);
        blocks(outline_->invisibleRootItem());
    }

    void blocks(QTreeWidgetItem* parent)
    {
        for (int row = 0; row < parent->childCount(); ++row) {
            auto* item = parent->child(row);
            const auto range = item->text(1);
            if (range.isEmpty()) continue;      // The expanded signature detail is a child, not another source block.
            QElapsedTimer elapsed;
            elapsed.start();
            outline_->scrollToItem(item);
            if (item->childCount()) item->setExpanded(true);
            else outline_->setCurrentItem(item);
            if (source_->textCursor().blockNumber() + 1 != range.section(QChar(0x2013), 0, 0).toInt())
                throw std::runtime_error("Block selection did not reach its source range");
            source_->viewport()->repaint();
            outline_->viewport()->repaint();
            blockPaint_.append(ms(elapsed));
            blocks(item);
            item->setExpanded(false);
        }
    }

    sub0canvas::desktop::Viewer& viewer_;
    QTreeWidget* files_;
    QTreeWidget* outline_;
    QPlainTextEdit* source_;
    QLabel* path_;
    QJsonArray filesSeen_, foldersSeen_, folderPaint_, filePaint_, blockPaint_;
};

}  // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    if (argc != 3) {
        std::cerr << "Usage: sub0canvas_desktop_walk REPOSITORY PINNED_COMMIT\n";
        return 2;
    }
    sub0canvas::desktop::applyStyle(app);
    sub0canvas::desktop::Viewer viewer;
    viewer.show();
    try {
        auto report = Walk(viewer).run(QString::fromLocal8Bit(argv[1]), QString::fromUtf8(argv[2]));
        report.insert("revision", viewer.findChild<QLabel*>("commit")->toolTip());
        report.insert("backend", viewer.findChild<QLabel*>("feedback")->text());
        std::cout << QJsonDocument(report).toJson(QJsonDocument::Compact).constData() << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
