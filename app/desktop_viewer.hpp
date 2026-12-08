#pragma once

#include "browse_session.hpp"

#include <QMainWindow>
#include <QThread>
#include <cstdint>

#include <atomic>

class QApplication;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace sub0canvas::desktop {

void applyStyle(QApplication& app);

class Viewer final : public QMainWindow
{
public:
    explicit Viewer(QWidget* parent = nullptr);
    ~Viewer() override;

    void openRepository(const QString& directory, const QString& revision);

private:
    void chooseRepository();
    void loadTree(QTreeWidgetItem* folder, std::uint64_t cursor);
    void openFile(QTreeWidgetItem* item);
    void showFile(io::BrowseFile file);
    void selectBlock(QTreeWidgetItem* item);
    void addCopyReference(QMenu& menu, const QString& reference);
    /// The reference of the smallest block listed that holds `line` (from 1); empty when none does.
    [[nodiscard]] QString referenceAt(int line) const;
    void clearFile(const QString& message);
    void showStatus(const QString& message);

    QThread thread_;
    QObject* worker_;
    std::optional<io::BrowseSession> session_;
    std::atomic_uint64_t sessionVersion_{0}, fileVersion_{0};
    bool rootPending_ = false;

    QLineEdit* directory_;
    QLineEdit* revision_;
    QLabel* commit_;
    QLabel* feedback_;
    QLabel* filePath_;
    QLabel* outlineCount_;
    QTreeWidget* files_;
    QTreeWidget* outline_;
    QPlainTextEdit* source_;
};

}  // namespace sub0canvas::desktop
