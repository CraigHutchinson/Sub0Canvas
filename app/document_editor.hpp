#pragma once
// The `document.edit` command on a working tree (docs/AUTHORING.md section 3): plan it against the text the client read, pass the command gate, record it
// in the actor's private log (the commit point: `canvas.edit@1` and its receipt in one commit), then write the file if it still holds the text edited. A
// journal under the repository's git directory lets a write that the process did not live to make be made at the next call.
#include "git_ref_document.hpp"

#include "sub0canvas/canvas_events.hpp"
#include "sub0canvas/command_gate.hpp"

#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sub0canvas::app {

/// What a manifest says of the edit command.
[[nodiscard]] const CommandSpec& documentEditCommand();

struct EditorOptions
{
    std::string repo{};       ///< the working tree
    std::string actor{};      ///< who the transport vouches for: `person/<name>` or `agent/<name>`
    std::string document{};   ///< the log's name; empty: the repository's default
    std::function<Instant()> clock{};   ///< seconds since 1970; empty: the system's
};

/// One request to edit a file. `base` is the content id of the text the client read.
struct EditAsked
{
    std::string path, base;
    std::vector<TextChange> changes;
};

struct EditAnswer
{
    std::string result;      ///< the members of the answer as a JSON object: `path`, `textId`, `rebased`, `event`
    bool replayed = false;   ///< done before under this request name: nothing was done now
    /// false: recorded, but the file changed before it could be written, and was left as it is. Of a request done before: the file no longer holds
    /// that text.
    bool written = true;
    std::vector<std::string> recovered{};   ///< files whose earlier recorded edit was written by this call
    std::string head{};                     ///< the commit the working tree was on
};

/// Call it from one thread at a time. Several processes may edit one repository: one lock of the clone orders their writes. Another program saving the
/// file in the instant between the last look at it and the rename that replaces it is not seen.
///
/// An editor kept for several requests keeps the log it has read and reads only what is new, so an edit costs the same however long the log is. A log that
/// no longer continues what was read, a late event of another writer, or a write that failed, makes it read the log afresh. A log not named in its options
/// is the one `HEAD` commits to, settled again at each edit where `HEAD` has moved.
class DocumentEditor
{
public:
    explicit DocumentEditor(EditorOptions options);
    DocumentEditor(DocumentEditor&&) noexcept;
    DocumentEditor& operator=(DocumentEditor&&) noexcept;
    ~DocumentEditor();

    /// What a confirmation of `asked` is bound to: this repository and log, as well as who asks and what.
    [[nodiscard]] CommandAsked bound(const std::string& session, const std::string& requestId, const std::string& digest) const;
    /// A confirmation for a request not yet made.
    [[nodiscard]] std::expected<Confirmation, CommandRefusal> prepare(CommandGate& gate, const CommandAsked& asked);
    /// Does the edit, or says why not. A refusal changes nothing. Codes: the gate's, `planEdit`'s, `not-editable`, `quota`, `not-available`.
    [[nodiscard]] std::expected<EditAnswer, CommandRefusal> edit(CommandGate& gate, const CommandAsked& asked, std::string_view confirmation,
                                                                 const EditAsked& wanted);
    /// Called after the log holds an edit and before the file is written: a test's seam for what can happen in between.
    void beforeWrite(std::function<void()> seam) { beforeWrite_ = std::move(seam); }

private:
    struct Opened;   ///< the open log, the store of its events and the working tree's reader
    [[nodiscard]] Instant now() const;
    /// The log, opened if it is not; `write` when a writer id must exist. What it holds is brought up to date by `catchUp`.
    [[nodiscard]] std::expected<Opened*, std::string> openLog(bool write);
    /// The open log, opened again under another name where `head` commits to one.
    [[nodiscard]] std::expected<Opened*, std::string> followHead(const std::string& head);
    /// Reads what the log holds and has not been read; with the writer's lock held, that is everything.
    [[nodiscard]] std::expected<void, std::string> catchUp();
    /// Makes the writes of this log and actor that were recorded and never made, of files nothing has touched since. Returns their paths.
    [[nodiscard]] std::vector<std::string> recover(const std::string& root, const std::string& journals, const std::string& log,
                                                   const CommandReceiptsState& done) const;

    EditorOptions options_;
    std::function<void()> beforeWrite_;
    std::unique_ptr<Opened> opened_;
};

}  // namespace sub0canvas::app
