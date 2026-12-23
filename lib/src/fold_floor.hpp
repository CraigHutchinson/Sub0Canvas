#pragma once
#include "sub0canvas/outline.hpp"

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace sub0canvas::detail {

/// The files a floor has raised, each to its level.
using RaisedLevels = std::map<std::string, FoldLevel, std::less<>>;

/// `spec` with a whole-file level for each raised file, in front of the reader's requests, which rank above and still win.
[[nodiscard]] FoldSpec withRaised(FoldSpec spec, const RaisedLevels& raised);

/// `spec` with the requests that bring a view of `paths`, nearest first (`byFocus`), up to its floor, by raising whole files a level at a time without passing the workspace budget.
/// `cost` gives the bytes the view has with the given files raised. It is asked once per file and level, and each question differs from the answered one
/// before it by one file, so a caller that keeps each file's bytes renders each file once per level rather than the whole view once per question.
[[nodiscard]] FoldSpec raisedToFloor(const FoldSpec& spec, const std::vector<std::string>& paths, const std::function<std::size_t(const RaisedLevels&)>& cost);

/// A source that reads each (revision, path) and lists each (revision, scope) once, for the life of one operation that renders the same files repeatedly.
class ReadOnceSource final : public DocumentSource
{
public:
    explicit ReadOnceSource(const DocumentSource& base) : base_(base) {}

    [[nodiscard]] History history(const std::string& to, const Scope& scope, std::size_t limit) const override { return base_.history(to, scope, limit); }
    [[nodiscard]] std::optional<std::vector<PathChange>> changes(const std::string& parent, const std::string& revision) const override
    {
        return base_.changes(parent, revision);
    }
    [[nodiscard]] std::vector<FileText> read(const std::vector<FileRef>& refs) const override
    {
        std::vector<FileRef> asked;   // one batch for what is not yet held
        for (const auto& ref : refs)
            if (texts_.try_emplace({ref.revision, ref.path}).second) asked.push_back(ref);
        if (!asked.empty()) {
            auto answers = base_.read(asked);
            for (std::size_t i = 0; i < asked.size() && i < answers.size(); ++i) texts_[{asked[i].revision, asked[i].path}] = std::move(answers[i]);
        }
        std::vector<FileText> out;
        out.reserve(refs.size());
        for (const auto& ref : refs) out.push_back(texts_.at({ref.revision, ref.path}));
        return out;
    }
    [[nodiscard]] Listing list(const std::string& revision, const Scope& scope) const override
    {
        const auto [at, fresh] = listings_.try_emplace({revision, scope});
        if (fresh) at->second = base_.list(revision, scope);
        return at->second;
    }
    [[nodiscard]] std::optional<std::string> resolve(const std::string& name) const override { return base_.resolve(name); }

private:
    const DocumentSource& base_;
    mutable std::map<std::pair<std::string, std::string>, FileText> texts_;
    mutable std::map<std::pair<std::string, Scope>, Listing> listings_;
};

}  // namespace sub0canvas::detail
