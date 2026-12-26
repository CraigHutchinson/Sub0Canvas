#pragma once
// Writing the files of a directory, in one place (docs/DECISIONS.md section 13): the section edit an agent asks for, the atomic replace every writer uses, and
// the claims and last-put notes that the writers of one directory share. A directory needs no git repository: the claim log is a file under
// `.sub0canvas-lock/` at the repository's top, else at the directory itself.
#include "sub0canvas/claims.hpp"
#include "sub0canvas/source.hpp"

#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::app {

/// Whether `file` exists and holds bytes whose content id equals `textId`.
[[nodiscard]] bool fileHolds(const std::filesystem::path& file, std::string_view textId);

/// Whether a writer may write `file`: it resolves (links followed) to a place under `top` that is neither git's own folder nor the claim book's.
[[nodiscard]] bool writableUnder(const std::filesystem::path& top, const std::filesystem::path& file);

enum class Wrote { yes, moved, failed };

/// Replaces the text whose content id is `base` at once, keeping who may read, write and run the file. It goes through a temporary file beside it, under a name
/// nothing holds. A file that no longer holds `base` once the new text is on the device is left alone (`moved`).
[[nodiscard]] Wrote replaceFile(const std::filesystem::path& file, std::string_view base, std::string_view text);
/// Removes what a process that ended while writing `text` to `file` left beside it.
void removeLeftovers(const std::filesystem::path& file, std::string_view text);

/// One file of a publication: the text it is to hold and the content id it held when read; an empty `base` creates it, and only where nothing is there.
struct FileWrite
{
    std::filesystem::path file;
    std::string base, text;
};
/// Why `write` cannot be made now (its file no longer holds `base`, or exists where it is to be created), or nullopt.
[[nodiscard]] std::optional<std::string> staleness(const FileWrite& write);
/// Makes every write or says why not; when one fails, those made before it are put back. With several, what is to be written is put in `journal` first (in the
/// claim book's folder: its paths are told from the folder above that one, and every file is under it): a process that ends part way leaves it, and the next
/// `recoverWrites` finishes the writes of files nothing else has touched. Callers hold the directory's claim book across this.
[[nodiscard]] std::expected<void, std::string> publishFiles(const std::vector<FileWrite>& writes, const std::filesystem::path& journal);
/// Finishes what `journal` records and removes it; nothing to do without one.
void recoverWrites(const std::filesystem::path& journal);

/// Writes the files `source` holds under `scope` at `revision` into the folder `into`, only where nothing is there: a file already holding the same text is
/// left, one holding anything else refuses the whole, and nothing is written. Returns the paths written. A gate's workspace or a product is made this way.
[[nodiscard]] std::expected<std::vector<std::string>, std::string> materialise(const DocumentSource& source, const std::string& revision, const Scope& scope,
                                                                             const std::filesystem::path& into);

/// One section edit, against a text the caller holds (the file's, or one it has staged over it).
struct SectionEdit
{
    std::string path;                  ///< repository-relative, `/` separated: the language is its name's
    std::string op = "replace";        ///< `replace`, `before`, `after` a target; `front` or `back` of the file
    std::string target;                ///< a fold target's name or address (`Class.method`, `N::f`, a heading); unused for front and back
    std::string content;
    bool ensureNewline = true;         ///< an insertion at the end of a file ends with a newline even where the file did not
};
struct SectionEdited
{
    std::string text;
    int first = 0, last = 0;           ///< the lines replaced, `last == first - 1` for an insertion before `first`
    int newLines = 0;
};
/// Why writing `after` over `before` would publish broken source, or nullopt when it would not. Python is judged by CPython's own parser (the interpreter
/// named by `SUB0CANVAS_PYTHON`, else `python3`): a file that does not parse is refused. Every other language with a grammar, and Python without an
/// interpreter, is refused when the grammar finds more errors than it did before.
[[nodiscard]] std::optional<std::string> syntaxRefusal(const std::string& path, std::string_view before, std::string_view after);

/// The text after `edit`: line ends, the byte order mark and indentation are kept. Refused, with the reason, when the target is missing or ambiguous, does not
/// stand on whole lines, or the result no longer parses where `text` did.
[[nodiscard]] std::expected<SectionEdited, std::string> editSection(std::string_view text, const SectionEdit& edit);

/// The lines of `path` a target names in `text`; the error says why none or several.
[[nodiscard]] std::expected<std::pair<int, int>, std::string> targetLines(const std::string& path, std::string_view text, std::string_view target);

/// A live claim on a section, as a caller names it.
struct SectionClaim
{
    std::string path, target, actor;
    Instant expires = 0;
};
/// The note of where an actor last wrote.
struct LastPut
{
    std::string actor, path, target, sha;
    int line = 0, lines = 0;
};

/// The claims and last-put notes of one directory, locked for as long as it is held: what is read cannot change before it is written.
class ClaimBook
{
public:
    static constexpr Instant kTtl = 60;   ///< seconds a claim lasts unless the caller says otherwise

    /// The book of the directory holding `root`; `prefix()` is `root` within it. `write` false reads an absent book as empty and creates nothing.
    [[nodiscard]] static std::expected<ClaimBook, std::string> open(const std::filesystem::path& root, bool write);
    ClaimBook(ClaimBook&&) noexcept;
    ClaimBook& operator=(ClaimBook&&) noexcept;
    ~ClaimBook();

    /// `""`, or `sub/dir/`.
    [[nodiscard]] const std::string& prefix() const;
    /// Where a publication of several files records what it is about to write; opening the book to write finishes one left there.
    [[nodiscard]] std::filesystem::path journal() const;

    /// Live claims at `now` of files under `prefix()`, paths given from `root`.
    [[nodiscard]] std::vector<SectionClaim> claims(Instant now) const;
    /// Takes or renews the claim of `actor`; the holder's claim when another has it.
    [[nodiscard]] std::expected<std::optional<SectionClaim>, std::string> take(const std::string& path, const std::string& target, const std::string& actor,
                                                                             Instant now, Instant ttl = kTtl);
    [[nodiscard]] std::expected<void, std::string> release(const std::string& path, const std::string& target, const std::string& actor, Instant now);
    /// Another actor's claim that writing `after` over `before` in `path` would cross: its section holds a changed line.
    [[nodiscard]] std::optional<SectionClaim> crossed(const std::string& path, std::string_view before, std::string_view after, const std::string& actor,
                                                     Instant now) const;
    void note(const LastPut& put);
    /// The last put of `actor`, on `path` when it names one.
    [[nodiscard]] std::optional<LastPut> lastPut(const std::string& actor, const std::string& path = {}) const;
    /// What went wrong writing the log, empty when nothing did.
    [[nodiscard]] std::string error() const;

private:
    struct Open;
    explicit ClaimBook(std::unique_ptr<Open> open);
    std::unique_ptr<Open> open_;
};

}  // namespace sub0canvas::app
