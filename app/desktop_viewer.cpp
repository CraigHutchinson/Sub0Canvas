#include "desktop_viewer.hpp"
#include "desktop_style.hpp"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFrame>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QStyleFactory>
#include <QTextBlock>
#include <QTextDocument>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <cstdint>

#include <algorithm>
#include <memory>

namespace sub0canvas::desktop {
namespace {

constexpr int kPath = Qt::UserRole;
constexpr int kKind = Qt::UserRole + 1;
constexpr int kCursor = Qt::UserRole + 2;
constexpr int kLoaded = Qt::UserRole + 3;
constexpr int kPending = Qt::UserRole + 4;
constexpr int kFirst = Qt::UserRole;
constexpr int kReference = Qt::UserRole + 100;
constexpr int kLast = Qt::UserRole + 1;

enum ItemKind { fileItem, folderItem, pageItem };
constexpr auto kMuted = "#90969e";

QString utf8(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// Repository text as a tooltip shows it: Qt takes text that looks like markup for markup, which would draw a name or a heading and load what it names.
QString plainTip(const QString& text)
{
    return Qt::convertFromPlainText(text);
}

std::string bytes(QByteArray data)
{
    return data.toStdString();
}

QIcon entryIcon(bool folder)
{
    QPixmap icon(16, 16);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(folder ? "#d0a77f" : "#8694a0"), 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (folder) {
        painter.drawPolyline(QPolygonF{{1.5, 12.5}, {1.5, 4.5}, {6, 4.5}, {7.5, 6}, {14, 6}, {14, 12.5}, {1.5, 12.5}});
    } else {
        painter.drawPolyline(QPolygonF{{4, 13.5}, {4, 2.5}, {9, 2.5}, {12, 5.5}, {12, 13.5}, {4, 13.5}});
        painter.drawPolyline(QPolygonF{{9, 2.5}, {9, 5.5}, {12, 5.5}});
    }
    return QIcon(icon);
}

class SourceView final : public QPlainTextEdit
{
public:
    SourceView()
    {
        auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPointSizeF(10.5);
        setFont(font);
        setReadOnly(true);
        setLineWrapMode(QPlainTextEdit::NoWrap);
        setFrameShape(QFrame::NoFrame);
        gutter_.setAttribute(Qt::WA_TransparentForMouseEvents);
        connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateGutter(); });
        connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& area, int scroll) {
            if (scroll) gutter_.scroll(0, scroll);
            else gutter_.update(0, area.y(), gutter_.width(), area.height());
        });
        updateGutter();
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QPlainTextEdit::resizeEvent(event);
        updateGutter();
    }

private:
    class Gutter final : public QWidget
    {
    public:
        explicit Gutter(SourceView& source) : QWidget(&source), source_(source) {}

    protected:
        void paintEvent(QPaintEvent*) override { source_.drawNumbers(*this); }

    private:
        SourceView& source_;
    };

    void updateGutter()
    {
        const auto area = contentsRect();
        const int width = 25 + fontMetrics().horizontalAdvance(QLatin1Char('0')) * QString::number(blockCount()).size();
        setViewportMargins(width, 0, 0, 0);
        gutter_.setGeometry(area.left(), area.top(), width, area.height());
        gutter_.update();
    }

    void drawNumbers(QWidget& gutter)
    {
        QPainter painter(&gutter);
        painter.fillRect(gutter.rect(), QColor("#202327"));
        painter.setPen(QColor("#303439"));
        painter.drawLine(gutter.width() - 1, 0, gutter.width() - 1, gutter.height());
        painter.setPen(QColor(kMuted));
        if (document()->isEmpty()) return;
        auto line = firstVisibleBlock();
        while (line.isValid()) {
            const auto y = qRound(blockBoundingGeometry(line).translated(contentOffset()).top());
            if (y >= gutter.height()) break;
            if (line.isVisible())
                painter.drawText(0, y, gutter.width() - 12, fontMetrics().height(),
                                 Qt::AlignRight | Qt::AlignVCenter, QString::number(line.blockNumber() + 1));
            line = line.next();
        }
    }

    Gutter gutter_{*this};
};

QWidget* pane(const QString& title, QWidget* content, QLabel*& detail)
{
    auto* panel = new QFrame;
    panel->setObjectName(QStringLiteral("pane"));
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* header = new QWidget;
    header->setObjectName(QStringLiteral("paneHeader"));
    auto* row = new QHBoxLayout(header);
    row->setContentsMargins(13, 0, 13, 0);
    row->setSpacing(12);
    auto* name = new QLabel(title);
    name->setProperty("caption", true);
    row->addWidget(name);
    detail = new QLabel;
    detail->setObjectName(QStringLiteral("detail"));
    detail->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    row->addWidget(detail, 1);
    layout->addWidget(header);
    layout->addWidget(content, 1);
    return panel;
}

void configureTree(QTreeWidget& tree, QString name)
{
    tree.setObjectName(name);
    tree.setAccessibleName(name);
    tree.setFrameShape(QFrame::NoFrame);
    tree.setUniformRowHeights(true);
    tree.setIndentation(17);
    tree.setHeaderHidden(true);
    tree.setSelectionMode(QAbstractItemView::SingleSelection);
    tree.setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
}

}  // namespace

void applyStyle(QApplication& app)
{
    if (auto* fusion = QStyleFactory::create(QStringLiteral("Fusion"))) app.setStyle(fusion);
    QPalette palette;
    palette.setColor(QPalette::Window, QColor("#1b1d20"));
    palette.setColor(QPalette::WindowText, QColor("#e3e5e7"));
    palette.setColor(QPalette::Base, QColor("#222529"));
    palette.setColor(QPalette::AlternateBase, QColor("#2a2d32"));
    palette.setColor(QPalette::Text, QColor("#e3e5e7"));
    palette.setColor(QPalette::Button, QColor("#282b2f"));
    palette.setColor(QPalette::ButtonText, QColor("#e3e5e7"));
    palette.setColor(QPalette::Highlight, QColor("#4b3c32"));
    palette.setColor(QPalette::HighlightedText, QColor("#fff0e1"));
    palette.setColor(QPalette::PlaceholderText, QColor(kMuted));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor("#7c828a"));
    app.setPalette(palette);
    auto font = app.font();
    font.setPointSize(10);
    app.setFont(font);
    app.setStyleSheet(QString::fromLatin1(kDesktopStyle));
}

Viewer::Viewer(QWidget* parent)
    : QMainWindow(parent), worker_(new QObject)
{
    setWindowTitle(QStringLiteral("Sub0Canvas"));
    setMinimumSize(770, 480);
    resize(1280, 800);

    worker_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);
    thread_.start();

    auto* surface = new QWidget;
    surface->setObjectName(QStringLiteral("surface"));
    auto* layout = new QVBoxLayout(surface);
    layout->setContentsMargins(16, 14, 16, 10);
    layout->setSpacing(10);

    auto* toolbar = new QHBoxLayout;
    toolbar->setSpacing(8);
    auto* brand = new QLabel(QStringLiteral("Sub0Canvas"));
    brand->setObjectName(QStringLiteral("brand"));
    toolbar->addWidget(brand);
    toolbar->addSpacing(10);
    auto* repoLabel = new QLabel(QStringLiteral("&Repository"));
    auto* revLabel = new QLabel(QStringLiteral("Re&vision"));
    directory_ = new QLineEdit;
    directory_->setObjectName(QStringLiteral("repository"));
    directory_->setPlaceholderText(QStringLiteral("Local repository path"));
    repoLabel->setBuddy(directory_);
    toolbar->addWidget(repoLabel);
    toolbar->addWidget(directory_, 1);
    auto* choose = new QPushButton(QStringLiteral("Browse…"));
    choose->setToolTip(QStringLiteral("Choose a repository folder (Ctrl+O)"));
    toolbar->addWidget(choose);
    toolbar->addSpacing(8);
    revision_ = new QLineEdit(QStringLiteral("HEAD"));
    revision_->setObjectName(QStringLiteral("revision"));
    revision_->setFixedWidth(112);
    revLabel->setBuddy(revision_);
    toolbar->addWidget(revLabel);
    toolbar->addWidget(revision_);
    auto* open = new QPushButton(QStringLiteral("Open"));
    open->setObjectName(QStringLiteral("openButton"));
    toolbar->addWidget(open);
    layout->addLayout(toolbar);

    auto* panes = new QSplitter(Qt::Horizontal);
    panes->setChildrenCollapsible(false);
    panes->setHandleWidth(8);
    files_ = new QTreeWidget;
    configureTree(*files_, QStringLiteral("Files"));
    files_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    files_->setMinimumWidth(150);
    QLabel* fileDetail;
    panes->addWidget(pane(QStringLiteral("FILES"), files_, fileDetail));
    fileDetail->hide();

    source_ = new SourceView;
    source_->setObjectName(QStringLiteral("source"));
    source_->setAccessibleName(QStringLiteral("Source code"));
    source_->setMinimumWidth(270);
    panes->addWidget(pane(QStringLiteral("SOURCE"), source_, filePath_));
    filePath_->setObjectName(QStringLiteral("filePath"));
    filePath_->setTextFormat(Qt::PlainText);

    outline_ = new QTreeWidget;
    configureTree(*outline_, QStringLiteral("Blocks"));
    outline_->setColumnCount(2);
    outline_->header()->setStretchLastSection(false);
    outline_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    outline_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    outline_->setMinimumWidth(150);
    panes->addWidget(pane(QStringLiteral("BLOCKS"), outline_, outlineCount_));
    outlineCount_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    panes->setStretchFactor(0, 1);
    panes->setStretchFactor(1, 1);
    panes->setStretchFactor(2, 1);
    panes->setSizes({235, 700, 265});
    layout->addWidget(panes, 1);

    auto* status = new QHBoxLayout;
    commit_ = new QLabel;
    commit_->setObjectName(QStringLiteral("commit"));
    const auto mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    commit_->setFont(mono);
    commit_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    feedback_ = new QLabel;
    feedback_->setObjectName(QStringLiteral("feedback"));
    status->addWidget(commit_);
    status->addStretch();
    status->addWidget(feedback_);
    layout->addLayout(status);
    setCentralWidget(surface);

    connect(choose, &QPushButton::clicked, this, &Viewer::chooseRepository);
    auto* chooseShortcut = new QShortcut(QKeySequence::Open, this);
    connect(chooseShortcut, &QShortcut::activated, this, &Viewer::chooseRepository);
    const auto reopen = [this] { openRepository(directory_->text(), revision_->text()); };
    connect(open, &QPushButton::clicked, this, reopen);
    connect(directory_, &QLineEdit::returnPressed, this, reopen);
    connect(revision_, &QLineEdit::returnPressed, this, reopen);
    connect(files_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) {
        if (item->data(0, kKind).toInt() == folderItem && !item->data(0, kLoaded).toBool())
            loadTree(item, 0);
    });
    const auto loadPage = [this](QTreeWidgetItem* item) {
        if (item->data(0, kKind).toInt() == pageItem)
            loadTree(item->parent(), item->data(0, kCursor).toULongLong());
    };
    connect(files_, &QTreeWidget::itemClicked, this, loadPage);
    connect(files_, &QTreeWidget::itemActivated, this, loadPage);
    connect(files_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item, QTreeWidgetItem*) {
        if (item && item->data(0, kKind).toInt() == fileItem) openFile(item);
    });
    connect(outline_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item, QTreeWidgetItem*) {
        if (item) selectBlock(item);
    });
    connect(outline_, &QTreeWidget::itemExpanded, this, &Viewer::selectBlock);
    // A block is pointed at from its row or from any line of its source: both menus copy the same reference.
    outline_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(outline_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        auto* item = outline_->itemAt(at);
        if (!item) return;
        QMenu menu(this);
        addCopyReference(menu, item->data(0, kReference).toString());
        menu.exec(outline_->viewport()->mapToGlobal(at));
    });
    source_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(source_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        const std::unique_ptr<QMenu> menu(source_->createStandardContextMenu());
        if (const auto reference = referenceAt(source_->cursorForPosition(at).blockNumber() + 1); !reference.isEmpty()) {
            menu->addSeparator();
            addCopyReference(*menu, reference);
        }
        menu->exec(source_->viewport()->mapToGlobal(at));
    });
    clearFile(QStringLiteral("Open a repository, then select a file."));
}

Viewer::~Viewer()
{
    ++sessionVersion_;
    thread_.quit();
    thread_.wait();
}

void Viewer::chooseRepository()
{
    const auto directory = QFileDialog::getExistingDirectory(this, QStringLiteral("Open local Git repository"), directory_->text());
    if (!directory.isEmpty()) openRepository(directory, revision_->text());
}

void Viewer::openRepository(const QString& directory, const QString& revision)
{
    if (directory.trimmed().isEmpty()) {
        directory_->setFocus();
        showStatus(QStringLiteral("Enter a local Git repository path."));
        return;
    }
    directory_->setText(QDir(directory).absolutePath());
    const auto ref = revision.trimmed().isEmpty() ? QStringLiteral("HEAD") : revision.trimmed();
    revision_->setText(ref);
    const auto generation = ++sessionVersion_;
    ++fileVersion_;
    files_->clear();
    rootPending_ = false;
    commit_->clear();
    commit_->setToolTip({});
    clearFile(QStringLiteral("Opening repository…"));
    showStatus({});
    auto repo = bytes(QFile::encodeName(directory_->text()));
    QMetaObject::invokeMethod(worker_, [this, generation, repo = std::move(repo), ref = bytes(ref.toUtf8())] {
        if (sessionVersion_ != generation) return;
#ifdef SUB0CANVAS_HAS_LIBGIT2
        auto opened = io::BrowseSession::open(repo, ref, io::GitAccess::libgit2);
        const bool native = opened.has_value();
        if (!native) opened = io::BrowseSession::open(repo, ref);
#else
        const bool native = false;
        auto opened = io::BrowseSession::open(repo, ref);
#endif
        session_.reset();
        if (opened) session_.emplace(std::move(*opened));
        const auto id = session_ ? utf8(session_->revision()) : QString{};
        QMetaObject::invokeMethod(this, [this, generation, id, native] {
            if (sessionVersion_ != generation) return;
            if (id.isEmpty()) {
                clearFile(QStringLiteral("Repository or revision unavailable."));
                showStatus(QStringLiteral("Check the path and revision, then try again."));
                return;
            }
            commit_->setText(id.left(12));
            commit_->setToolTip(id);
            clearFile(QStringLiteral("Select a file to view its source."));
            showStatus(native ? QStringLiteral("Read-only · libgit2") : QStringLiteral("Read-only · Git CLI"));
            loadTree(nullptr, 0);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Viewer::loadTree(QTreeWidgetItem* folder, std::uint64_t cursor)
{
    if (folder) {
        if (folder->data(0, kPending).toBool()) return;
        folder->setData(0, kPending, true);
    } else {
        if (rootPending_) return;
        rootPending_ = true;
    }
    const auto generation = sessionVersion_.load();
    auto path = folder ? bytes(folder->data(0, kPath).toByteArray()) : std::string{};
    QMetaObject::invokeMethod(worker_, [this, generation, folder, cursor, path = std::move(path)] {
        if (sessionVersion_ != generation || !session_) return;
        auto result = session_->tree(path, cursor);
        QMetaObject::invokeMethod(this, [this, generation, folder, cursor, result = std::move(result)] {
            if (sessionVersion_ != generation) return;
            if (folder) folder->setData(0, kPending, false);
            else rootPending_ = false;
            if (!result) {
                showStatus(QStringLiteral("Folder unavailable."));
                return;
            }
            if (folder) folder->setData(0, kLoaded, true);
            auto* parent = folder ? folder : files_->invisibleRootItem();
            if (cursor != 0) delete parent->takeChild(parent->childCount() - 1);
            const auto prefix = folder ? folder->data(0, kPath).toByteArray() : QByteArray{};
            static const auto fileIcon = entryIcon(false);
            static const auto folderIcon = entryIcon(true);
            for (const auto& entry : result->entries) {
                auto* item = new QTreeWidgetItem(parent, {utf8(entry.name)});
                const auto name = QByteArray(entry.name.data(), static_cast<qsizetype>(entry.name.size()));
                item->setData(0, kPath, prefix.isEmpty() ? name : prefix + '/' + name);
                item->setToolTip(0, plainTip(utf8(entry.name)));
                item->setData(0, kKind, entry.folder ? folderItem : fileItem);
                item->setIcon(0, entry.folder ? folderIcon : fileIcon);
                if (entry.folder) item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
            }
            if (result->next) {
                auto* more = new QTreeWidgetItem(parent, {QStringLiteral("Load more…")});
                more->setForeground(0, QColor("#d0a77f"));
                more->setData(0, kKind, pageItem);
                more->setData(0, kCursor, static_cast<qulonglong>(*result->next));
            } else if (folder) {
                folder->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicatorWhenChildless);
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Viewer::openFile(QTreeWidgetItem* item)
{
    const auto generation = sessionVersion_.load();
    const auto selection = ++fileVersion_;
    auto path = item->data(0, kPath).toByteArray();
    clearFile(QStringLiteral("Loading source…"));
    filePath_->setText(QString::fromUtf8(path));
    filePath_->setToolTip(plainTip(filePath_->text()));
    QMetaObject::invokeMethod(worker_, [this, generation, selection, path = bytes(path)] {
        if (sessionVersion_ != generation || fileVersion_ != selection || !session_) return;
        auto result = session_->file(path);
        QMetaObject::invokeMethod(this, [this, generation, selection, result = std::move(result)]() mutable {
            if (sessionVersion_ != generation || fileVersion_ != selection) return;
            if (result) showFile(std::move(*result));
            else source_->setPlaceholderText(QStringLiteral("File path unavailable."));
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void Viewer::showFile(io::BrowseFile file)
{
    switch (file.status) {
    case io::BrowseFileStatus::binary:
        source_->setPlaceholderText(QStringLiteral("Binary file · %1 bytes").arg(file.bytes));
        return;
    case io::BrowseFileStatus::oversized:
        source_->setPlaceholderText(QStringLiteral("File exceeds the 256 KiB preview limit · %1 bytes").arg(file.bytes));
        return;
    case io::BrowseFileStatus::unavailable:
        source_->setPlaceholderText(QStringLiteral("File unavailable at this revision."));
        return;
    case io::BrowseFileStatus::text: break;
    }

    source_->setPlaceholderText(file.text.empty() ? QStringLiteral("Empty file.") : QString{});
    source_->setPlainText(utf8(file.text));
    outlineCount_->setText(file.support.empty() ? QString::number(file.blocks.size())
                                                : QStringLiteral("%1 · %2").arg(file.blocks.size()).arg(
                                                      file.support == "legacy" ? QStringLiteral("legacy outliner") : QStringLiteral("no outliner")));
    std::vector<QTreeWidgetItem*> ancestors;
    for (const auto& block : file.blocks) {
        while (!ancestors.empty()) {
            const auto first = ancestors.back()->data(0, kFirst).toInt();
            const auto last = ancestors.back()->data(0, kLast).toInt();
            if (first <= block.first && last >= block.last && (first < block.first || last > block.last)) break;
            ancestors.pop_back();
        }
        auto* item = new QTreeWidgetItem(ancestors.empty() ? outline_->invisibleRootItem() : ancestors.back());
        item->setText(0, utf8(block.name.empty() ? block.signature : block.name));
        item->setToolTip(0, plainTip(utf8(block.signature)));
        item->setText(1, block.first == block.last ? QString::number(block.first) : QStringLiteral("%1–%2").arg(block.first).arg(block.last));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setForeground(1, QColor(kMuted));
        item->setData(0, kFirst, block.first);
        item->setData(0, kLast, block.last);
        item->setData(0, kReference, utf8(block.reference));
        if (!block.signature.empty() && block.signature != block.name) {
            auto* signature = new QTreeWidgetItem(item, {utf8(block.signature)});
            signature->setToolTip(0, plainTip(utf8(block.signature)));
            signature->setForeground(0, QColor(kMuted));
            signature->setData(0, kFirst, block.first);
            signature->setData(0, kLast, block.last);
            signature->setData(0, kReference, utf8(block.reference));
        }
        ancestors.push_back(item);
    }
}

void Viewer::addCopyReference(QMenu& menu, const QString& reference)
{
    menu.addAction(QStringLiteral("Copy block reference"), this, [reference] { QGuiApplication::clipboard()->setText(reference); });
}

QString Viewer::referenceAt(int line) const
{
    QString found;
    int size = 0;
    for (QTreeWidgetItemIterator it(outline_); *it; ++it) {
        const int first = (*it)->data(0, kFirst).toInt(), last = (*it)->data(0, kLast).toInt();
        if (line < first || line > last || (!found.isEmpty() && last - first >= size)) continue;
        found = (*it)->data(0, kReference).toString();
        size = last - first;
    }
    return found;
}

void Viewer::selectBlock(QTreeWidgetItem* item)
{
    const int first = item->data(0, kFirst).toInt();
    const int last = item->data(0, kLast).toInt();
    const auto start = source_->document()->findBlockByNumber(first - 1);
    const auto end = source_->document()->findBlockByNumber(last - 1);
    if (!start.isValid() || !end.isValid()) return;

    QTextCursor cursor(start);
    source_->setTextCursor(cursor);
    source_->centerCursor();
    const auto next = end.next();
    cursor.setPosition(next.isValid() ? next.position() : end.position() + end.length() - 1, QTextCursor::KeepAnchor);
    QTextEdit::ExtraSelection highlight;
    highlight.cursor = cursor;
    highlight.format.setBackground(QColor("#3e352d"));
    highlight.format.setProperty(QTextFormat::FullWidthSelection, true);
    source_->setExtraSelections({highlight});
}

void Viewer::clearFile(const QString& message)
{
    outline_->clear();
    outlineCount_->clear();
    source_->clear();
    source_->setExtraSelections({});
    source_->setPlaceholderText(message);
    filePath_->clear();
    filePath_->setToolTip({});
}

void Viewer::showStatus(const QString& message)
{
    feedback_->setText(message);
}

}  // namespace sub0canvas::desktop
