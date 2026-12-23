#pragma once
/// @file outline.hpp
/// Folded views of source files for small models (docs/CANVAS.md (Folded views)): like an editor that collapses braced regions, a file is shown as its structure
/// (includes, class and namespace lines, function signatures) with long bodies folded to one line that names the folded line range, and the worker asks
/// for the lines it needs with a READ request. Language-light and deterministic: braces for C++, JavaScript and the like, tree-sitter for Python.

#include "sub0canvas/fold_budget.hpp"
#include <cstddef>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "sub0canvas/blocks.hpp"
#include "sub0canvas/layer.hpp"
#include "sub0canvas/source.hpp"

namespace sub0canvas {

/// A foldable region: a function-like block. Line numbers are 1-based and inclusive; `first` is the signature line (the name line), `bodyFrom..bodyTo` the body: for braces `bodyTo` is the closing line, which stays visible, so a fold hides bodyFrom..bodyTo-1; for Python it is the last body line, all of it hidden.
struct FoldRegion
{
    int first = 0, bodyFrom = 0, bodyTo = 0;
    std::string name;   ///< the function's name as its signature line writes it ("" when none): qualified (`Parser::term`) where the source qualifies it
    int spanFirst = 0;  ///< the first line of the whole block, decorators included (R-BLK-6); equals `first` when there is none. A view and a SYMBOL edit start at `first`, the block index at `spanFirst`
    int closer = 0;
    std::string leaf{};  ///< local name supplied by the outliner when it differs from name
    [[nodiscard]] const std::string& localName() const { return leaf.empty() ? name : leaf; }
};

/// The fold policy over an outline: its function-like nodes as regions, only those worth folding unless `all`. Nothing here changes what a block is (R-BLK-12).
[[nodiscard]] std::vector<FoldRegion> foldRegionsOf(const Outline& outline, bool all = false);
/// The regions of a file, using the language selected by its path.
[[nodiscard]] std::vector<FoldRegion> foldRegionsFor(std::string_view path, const std::string& text, bool all = false);

/// A function a symbol names, under the address a view prints for it (`Parser/term`, `term@12`).
struct SymbolTarget
{
    std::string address;
    const OutlineNode* node = nullptr;   ///< into the outline given
};
/// The functions of `outline` that `symbol` names, by the rule a READ uses: its address or its whole name before a name that only ends it. One result is
/// the target; several are ambiguous; none means the file has no such function.
[[nodiscard]] std::vector<SymbolTarget> symbolTargets(const Outline& outline, std::string_view path, std::string_view symbol);

/// Amount of detail a fold keeps available in the view.
enum class FoldLevel { line, names, signatures, declarations, full };

/// Distinct records hidden by a fold. Only a bounded sample of addresses is retained.
struct FoldOverlayCount
{
    std::string layer;
    std::vector<std::string> addresses;
    std::size_t total = 0;
};

/// One fold in a pinned file. The endpoints are the inclusive source lines it hides.
struct FoldRecord
{
    std::string path, revision, target, label;
    int first = 0, last = 0;
    FoldLevel level = FoldLevel::names;
    std::vector<FoldOverlayCount> overlayCounts{};
};

/// `tree` is a derived row of a project fold (a folder line, a file header, a run): it has no source coordinates and is never editable (docs/FOLDING.md 11.3).
enum class FoldRowKind { source, changed, fold, unchanged, removed, notice, request, overlay, overlayFooter, tree };

/// What a derived row of a project fold stands for, so a frontend draws it without reading its text (docs/FOLDING.md 11.3). `openFile` is a header whose
/// file body follows, `file` a name only; `absent` says a requested folder or root is not there; `unavailable` marks a shown file whose text was not given.
enum class FoldTreeRole { none, folder, openFile, file, run, moreFolders, absent, unavailable };

/// Structured annotation carried by an overlay or its footer.
struct FoldAnnotation
{
    std::string address, kind, title;
    std::optional<FileRef> reference{};
    int line = 0, column = 0, endLine = 0, oldLine = 0;
    bool moved = false, repeated = false;
};

/// Owned row text for source and messages. Only source and changed rows have a source line number.
/// For a fold, foldIndex names the corresponding record. For an unchanged or removed run, count is its size.
struct FoldRow
{
    FoldRowKind kind;
    std::string text;
    int number = 0, count = 0;
    std::size_t foldIndex = 0;
    std::optional<FoldAnnotation> annotation{};
    FoldTreeRole role = FoldTreeRole::none;   ///< set on the rows `foldProject` derives
};

/// The ordered rows a frontend renders and the address of every folded range.
struct FoldView
{
    std::vector<FoldRow> rows;
    std::vector<FoldRecord> folds;
};

/// Render the numbered and derived rows used by agent views. Frontends can consume the same rows directly.
enum class FoldTextFormat { descriptive, ranges };
enum class FoldLineNumbers { all, nonWhitespace, folds };
/// What one rendered line, its newline included, costs the reader. Pure: the same line always costs the same. A view's cost is the sum over its lines, so a
/// budget or floor is in this unit (a consumer's tokens, say).
using FoldCost = std::function<std::size_t(std::string_view line)>;
struct FoldTextOptions
{
    FoldTextFormat format = FoldTextFormat::descriptive;
    FoldLineNumbers lineNumbers = FoldLineNumbers::all;
    FoldCost cost{};   ///< what `foldViewCost`, budgets and floors count; bytes when empty
};
[[nodiscard]] std::string renderFoldView(const FoldView& view, const FoldTextOptions& options = {});

/// Exact lines emitted by the renderer that represent view data rather than source.
using FoldEchoes = std::set<std::string, std::less<>>;
void collectFoldEchoes(const FoldView& view, FoldEchoes& echoes);

/// The last four issued views per path in an authoring session.
class FoldEchoWindow
{
public:
    void remember(std::string path, FoldEchoes echoes);
    [[nodiscard]] FoldEchoes forPath(std::string_view path) const;

private:
    std::map<std::string, std::deque<FoldEchoes>, std::less<>> recent_;
};

enum class FoldRequestKind { expand, detail, summary, adjust, revealRange };
enum class FoldApply { automatic, target, children, subtree };

/// A line range the caller has mapped forward through its hunks to a specific revision.
struct FoldMappedRange
{
    std::string revision;
    int first = 0, last = 0;
};

/// A request for one target in a file. An empty target describes the file; source ranges use first-last.
struct FoldRequest
{
    std::string path, target;
    FoldRequestKind kind = FoldRequestKind::expand;
    std::optional<FoldLevel> level;
    std::string revisionSeen{};
    std::optional<FoldMappedRange> mappedRange{};
    int steps = 0;                     ///< signed logical levels for adjust, saturated at the level bounds
    std::optional<FoldLevel> referenceLevel{}; ///< optional common baseline for a mixed-grade projection
    FoldApply apply = FoldApply::automatic;    ///< explicit structural selection for summary and adjust
};

enum class FoldPlacement { exact, moved, stale };

/// An anchor resolved by the caller at a specific revision. A moved anchor also identifies its former location.
struct FoldOverlayAnchor
{
    FileRef file;
    int line = 0, column = 0, endLine = 0;
    FoldPlacement placement = FoldPlacement::exact;
    FileRef oldFile{};
    int oldLine = 0;
};

struct FoldOverlayItem
{
    LayerItem item;
    std::vector<FoldOverlayAnchor> anchors;
};

/// One active layer in display order, with a record address prefix (for example, I for issues).
struct FoldOverlay
{
    char prefix;
    std::vector<FoldOverlayItem> items;
};

enum class FoldLevelOutcome { applied, hiddenByAncestor, budgetRefused, budgetReduced };

/// Declared intent and the level visible after planning and budget fitting.
struct FoldLevelResult
{
    FoldLevel requested;
    std::optional<FoldLevel> effective{};
    FoldLevelOutcome outcome = FoldLevelOutcome::applied;
};

/// A target in the same language-neutral hierarchy and address space used by the fold planner.
struct FoldScope
{
    std::string kind, name, target;
    int first, nameLine, last;
    std::optional<std::size_t> parent;
    std::optional<FoldLevel> level{};
    std::optional<FoldLevelResult> levelResult{};
    bool wholeLines = false;   ///< the provider verified that this span can be edited as whole lines
};

/// File scope and its addressable children in preorder, with provider provenance.
struct FoldStructure
{
    std::string language, provider;
    int lines;
    bool partial;
    std::vector<FoldScope> scopes;
    std::optional<FoldLevel> level{};
    std::optional<FoldLevelResult> levelResult{};
    OutlineSupport support = OutlineSupport::none;   ///< how well the file's structure is read
};

/// The scopes of a file's fold targets, with the address each prints (`FoldStructure::scopes`).
[[nodiscard]] std::vector<FoldScope> foldScopes(const Outline& foldTargets, std::string_view text);
/// The structure of the file `path` holding `text`, outlined as a fold view outlines it.
[[nodiscard]] FoldStructure foldStructure(std::string_view path, std::string_view text);
/// The address that names only the block called `name` at lines `first` to `last`; the line range when no address does.
[[nodiscard]] std::string blockTarget(std::span<const FoldScope> scopes, std::string_view name, int first, int last);
/// What a person pastes into a chat to point at a block (FOLDING.md 14.5): `path#target` in code ticks, its lines and, when given, the revision.
[[nodiscard]] std::string blockReference(std::string_view path, std::string_view target, int first, int last, std::string_view revision = {});

/// How a project fold lists a folder (docs/FOLDING.md 11.3, 11.6). Data, so a client may supply it.
struct FoldProjectPolicy
{
    std::size_t minRun = 3;       ///< the fewest untouched sibling files that collapse into one run line; fewer are listed by name
    std::size_t maxFolders = 64;  ///< the most closed subfolder lines one folder lists; the rest are counted in one line
    std::size_t maxRead = 512;    ///< the most files one view reads; further files stay at their name lines and a last row says how many
};

/// The initial detail level and ordered requests applied to the pinned files.
struct FoldSpec
{
    FoldLevel level = FoldLevel::names;
    std::vector<FoldRequest> requests;
    std::vector<FoldOverlay> overlays{};
    std::size_t overlaysPerLine = 3;
    std::optional<std::size_t> budget{};   ///< content bytes per file, with a one-line summary as the minimum
    bool includeStructure = false;        ///< include the addressable hierarchy used to plan the rows
    std::size_t autoExpandBodyLines = 0;   ///< show a callable body in full when its source line count is at most this value
    FoldTextOptions textOptions{};        ///< format used to measure the content budget
    std::optional<std::size_t> workspaceBudget{}; ///< combined content bytes across this batch of pinned files
    bool includeBudgetDemands = false;     ///< retain resolved demands for later projection
    /// The least content, in the cost's unit, a view should carry when the project has it: the other end of `workspaceBudget`. While the view is under it, whole files
    /// are raised a level at a time (those already asked for first), never past `workspaceBudget`, so a small project comes back whole and needs no request.
    std::optional<std::size_t> floor{};
    /// The caller's ranking of files by nearness to what the reader is working on, nearest first. It overrides the library's own ranking, which the floor uses
    /// for the rest: the files asked for, the files they include or import, the files of their folders, then by steps through the tree (FOLDING.md 4.5).
    std::vector<std::string> nearest{};
    FoldBudgetPolicy budgetPolicy{};
    FoldProjectPolicy project{};
};

/// A view at one requested source revision. Missing and unknown files keep their status.
struct FoldFileView
{
    FileRef file;
    Presence presence = Presence::unknown;
    FoldView view;
    std::optional<FoldStructure> structure{};
    std::vector<FoldBudgetDemand> budgetDemands{};
};

/// Fetch one batch from the source and build each pinned view in request order.
[[nodiscard]] std::vector<FoldFileView> foldView(const DocumentSource& source, const std::vector<FileRef>& files, const FoldSpec& spec = {}, FoldBudgetAudit* audit = nullptr);

/// The level of one target of one file: the file's path, `path#name`, or `path#name/*` and `/**` for its children or subtree (`path#*`, `path#**` of the
/// file). Read at the file's revision.
[[nodiscard]] FoldRequest foldSetting(const FileRef& file, std::string_view target, FoldLevel level);
/// One setting of a project fold by its address: a folder (`src/`, `./`; `src/*` its children, `src/**` its subtree), a file, or a target in a file
/// (`src/a.cpp#Parser::term`, `src/a.cpp#*`).
[[nodiscard]] FoldRequest foldTreeSetting(const std::string& revision, std::string_view target, FoldLevel level);

/// A folded project, folder or file: the rows of every folder line, file header, run and shown file in the single tree order (docs/FOLDING.md 11.5), as one
/// `FoldView` the one renderer prints. Line numbers and fold records are each file's own.
struct FoldProjectView
{
    FoldView view;
    std::vector<std::string> rowPath;   ///< the path each row belongs to (a folder ends in `/`, the project is `./`), parallel to `view.rows`
    std::size_t files = 0;              ///< files the listing holds under the root
    std::size_t read = 0;               ///< files whose text was read: the cost of the view, never more than the files shown above their name line
};

/// Fold the tree under `root` (`""` or `.` the project, `src/net/` a folder, `src/net/http.cpp` a file) at `revision`. `spec.level` is the root's level; requests whose path
/// ends in `/` set a folder (`apply` target, children or subtree) and the others go to the file they name. A folder at a level shows each child file one level
/// lower and each child folder at names at most (a folder at full: files at signatures, folders at names); ancestors of any request show at least names; runs of
/// untouched files at the line level collapse (`spec.project`). A closed folder is one listing row: it reads no file body.
[[nodiscard]] FoldProjectView foldProject(const DocumentSource& source, const std::string& revision, std::string_view root, const FoldSpec& spec = {});

/// Fit resolved file or projected rows to a shared budget, keeping later demands ahead of unrelated context.
[[nodiscard]] FoldBudgetFit budgetFoldViews(std::span<FoldFileView> views, std::size_t limit, const FoldTextOptions& options = {},
                                           FoldBudgetAudit* audit = nullptr, FoldBudgetPolicy policy = {});

/// What the pinned textual rendering costs: bytes, or the sum of `options.cost` over its lines.
[[nodiscard]] std::size_t foldViewCost(const FoldView& view, const FoldTextOptions& options = {});
/// Rendered bytes for a single target span at the selected level. Ambiguous or unknown addresses have no cost.
[[nodiscard]] std::optional<std::size_t> foldTargetCost(const FileRef& file, const std::string& text,
                                                        std::string_view target, FoldLevel level, std::size_t autoExpandBodyLines = 0);

/// Build the region preset at a caller-supplied path and revision.
/// The file as a numbered view (`  12| code`). Whole when it fits `budget` characters; otherwise bodies are folded
/// (`      ... (45 lines folded: 13-57; READ them to see)`), except regions that contain any of `focusLines` (lines named by a failure), which stay open
/// while the budget allows.
[[nodiscard]] std::string foldedViewFor(std::string_view path, const std::string& text, const std::vector<int>& focusLines, std::size_t budget,
                                        FoldEchoes* echoes = nullptr);

/// The numbered view with EVERY function body folded except the functions named in `openSymbols` (by full or last name; a name several share opens them all): the view of one section's
/// owner (a forked session sees its own function open and its neighbours as signatures), and with no names the outline of a file.
[[nodiscard]] std::string sectionViewFor(std::string_view path, const std::string& text, const std::vector<std::string>& openSymbols);

/// The whole file as a numbered view with each `// #region` marker region outside `open` folded to one line naming it and the functions it holds
/// (`      ... (8 lines folded: 2-9; region app.core: startLoop, stopLoop)`). A region named in `open` shows whole; a function named in `open` shows, and the
/// rest of the region around it stays folded to signatures. Code outside every region shows as it is, and line numbers are the file's.
[[nodiscard]] std::string regionView(const std::string& path, const std::string& text, const std::vector<std::string>& open);

/// One request to read lines: `=== READ: path LINES a-b ===` or `=== READ: path SYMBOL name ===`. A request that names only the path (`from`, `to` zero
/// and no symbol) asks for the outline: a whole file is never returned to a read.
struct ReadRequest { std::string path; int from = 0, to = 0; std::string symbol; };
/// All READ requests in a reply, in order.
[[nodiscard]] std::vector<ReadRequest> parseReadRequests(const std::string& reply);
/// An answer and the actual source lines shown. A notice or outline has no numbered range.
struct ReadAnswer { std::string text; int from = 0, to = 0; };
[[nodiscard]] ReadAnswer readAnswer(const ReadRequest& request, const std::string& text, int maxLines = 160);
/// The numbered lines a request asks for (at most `maxLines`), or a short message when the path, lines or symbol do not exist.
[[nodiscard]] std::string answerRead(const ReadRequest& r, const std::string& text, int maxLines = 160);

}  // namespace sub0canvas
