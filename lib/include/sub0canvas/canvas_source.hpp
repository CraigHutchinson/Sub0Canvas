#pragma once
/// @file canvas_source.hpp
/// A live `Canvas` as a document source (docs/FOLDING.md 13.1), so that a project view folds what the canvas holds with no copy of it. Pending edits go
/// over it with `EditedSource`, and other layers are mounted beside it with `CompositeSource` (composed_source.hpp).

#include "sub0canvas/canvas.hpp"
#include "sub0canvas/source.hpp"

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sub0canvas {

/// One revision of the files of a canvas, which is borrowed and must outlive it. Without pins it shows every file at its tip as it is when asked. With pins
/// (path to the canvas's revision number) it shows exactly those files at those revisions, whatever lands later.
class CanvasSource final : public DocumentSource
{
public:
    using Pins = std::map<std::string, int>;

    explicit CanvasSource(const Canvas& canvas, std::string revision = kWorktreeRevision) : canvas_(canvas), revision_(std::move(revision)) {}
    CanvasSource(const Canvas& canvas, Pins pins, std::string revision) : canvas_(canvas), pins_(std::move(pins)), revision_(std::move(revision)) {}
    CanvasSource(const Canvas&&, std::string = kWorktreeRevision) = delete;   // a temporary cannot outlive the source
    CanvasSource(const Canvas&&, Pins, std::string) = delete;

    /// The pins that hold every file of `canvas` where it is now.
    [[nodiscard]] static Pins pinsAtTip(const Canvas& canvas)
    {
        Pins pins;
        for (const auto& path : canvas.paths()) pins.emplace(path, canvas.revision(path));
        return pins;
    }

    [[nodiscard]] History history(const std::string& to, const Scope& scope, std::size_t) const override
    {
        return singleRevisionHistory(to, list(to, scope));
    }
    [[nodiscard]] std::optional<std::vector<PathChange>> changes(const std::string&, const std::string&) const override { return std::nullopt; }
    [[nodiscard]] std::vector<FileText> read(const std::vector<FileRef>& refs) const override
    {
        std::vector<FileText> out;
        out.reserve(refs.size());
        for (const FileRef& ref : refs) out.push_back(readOne(ref));
        return out;
    }
    [[nodiscard]] Listing list(const std::string& revision, const Scope& scope) const override
    {
        Listing out;
        if (revision != revision_) return out;
        out.known = true;
        const auto add = [&](const std::string& path) {
            if (inScope(scope, path)) out.paths.push_back(path);
        };
        if (pins_)
            for (const auto& [path, pinned] : *pins_) add(path);
        else
            for (const auto& path : canvas_.paths()) add(path);
        return out;
    }
    [[nodiscard]] std::optional<std::string> resolve(const std::string& name) const override
    {
        return name == revision_ ? std::optional<std::string>(revision_) : std::nullopt;
    }

private:
    [[nodiscard]] FileText readOne(const FileRef& ref) const
    {
        if (ref.revision != revision_) return FileText::unknown();
        if (!pins_) return canvas_.has(ref.path) ? FileText::known(canvas_.text(ref.path)) : FileText::missing();
        const auto pinned = pins_->find(ref.path);
        if (pinned == pins_->end()) return FileText::missing();
        // A revision the canvas no longer has (rewound, or the file added anew) is unknown, never another text.
        if (pinned->second < 1 || pinned->second > canvas_.revision(ref.path)) return FileText::unknown();
        return FileText::known(canvas_.textAt(ref.path, pinned->second));
    }

    const Canvas& canvas_;
    std::optional<Pins> pins_;
    std::string revision_;
};

}  // namespace sub0canvas
