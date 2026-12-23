#pragma once
/// @file blocks.hpp
/// Block discovery behind one seam (docs/clean/block-discovery/): every language's provider turns a text into the same result, an
/// `Outline` (a tree of nodes with kind, name, qualified name and spans), and `Languages` chooses the provider from what the file holds, with its path as the hint. Structure is DERIVED here, a pure
/// function of (text, language, provider version): what carries an identity and what a view folds are policies applied to the outline (`foldRegionsOf`,
/// outline.hpp), never a caller's reason to change what a block is (R-BLK-11, R-BLK-12).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <map>
#include <set>
#include <expected>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {

/// A definition written on the same lines as the one that holds the span: it has no block of its own, and a folded row still names it.
struct OutlineMember
{
    std::string kind, name;   ///< as `OutlineNode::kind` and `OutlineNode::qualifiedName`
};

/// One block of a file. Lines are 1-based and inclusive.
struct OutlineNode
{
    std::string kind;            ///< the LSP symbol-kind vocabulary, lower-case ("function", "method", "class", "namespace", ...)
    std::string name;            ///< the leaf name (`term` of `Parser::term`); empty when the provider could not name it, which never carries an identity (R-BLK-4)
    std::string qualifiedName;   ///< the path to it as the source writes it (`Parser::term`); equals `name` when unqualified
    int first = 0, last = 0;     ///< the whole span: signature (decorators and doc comments included, R-BLK-6) to the closing line
    int nameLine = 0;            ///< the line of the signature that carries the name
    int bodyFrom = 0, bodyTo = 0;///< the body range, including a closing delimiter when present
    std::string signature;       ///< the signature line, whitespace collapsed
    std::vector<OutlineNode> children;
    int closer = 0;              ///< the line of a closing delimiter, or zero when there is none
    std::string_view separator{"::"};   ///< what its language writes between the scopes of `qualifiedName`, "" when it has none; a static literal
    std::vector<OutlineMember> members{};   ///< fold targets only: same-line definitions and enumerators, for labels
    bool wholeLines = false;  ///< the provider verified this target owns both boundary lines, apart from indentation and trailing whitespace
};

/// Outline kinds with editable function spans.
[[nodiscard]] constexpr bool isFunctionKind(std::string_view kind)
{
    return kind == "function" || kind == "method";
}

/// Outline kinds whose body a viewer can fold.
[[nodiscard]] constexpr bool hasFoldableBody(std::string_view kind)
{
    return isFunctionKind(kind) || kind == "command";
}

/// How well a file's structure is read: by a grammar (`tree`), by a hand-written reader due for removal (`legacy`), or not at all (`none`). Separate from
/// `partial` (recovery from damage) and from an outline with no nodes (read, and holding no blocks).
enum class OutlineSupport { tree, legacy, none };

/// Bytes `[from, to)` of a text.
struct ByteRange
{
    std::size_t from = 0, to = 0;
};

/// A stretch of a text written in another language: a script or style body, a fenced code block, front matter. A provider says where it is and what the
/// source calls it; `Languages` decides what it is from its content, reads it, and places its blocks inside the block that holds it, with this text's lines.
struct EmbeddedRegion
{
    std::vector<ByteRange> ranges;  ///< its bytes in the text the provider was given, in order: several when the container interrupts it
    std::string hint;               ///< a type, `lang` or fence word, "" when the source says nothing
    bool identities = true;         ///< whether its blocks carry identities, or are only things to fold
    std::string language, provider; ///< what read it, filled by `Languages`; "" when nothing did
};

/// What a provider returns for one text.
struct Outline
{
    std::string language;                ///< "cpp", "python", ... ("" when the file is loose text)
    std::string provider;                ///< the provider's name and version ("treesitter-python@3"); recorded in the snapshot so a change of provider is reported (section 4.6)
    std::vector<OutlineNode> nodes;      ///< in file order; siblings disjoint
    bool partial = false;                ///< the provider recovered from incomplete source syntax
    bool markerPartial = false;          ///< source region markers are incomplete or inconsistent
    OutlineSupport support = OutlineSupport::none;   ///< set by `Languages` from the providers that served the file; the weakest of them
    std::vector<EmbeddedRegion> embedded{};   ///< the stretches written in other languages
    /// The lines (first and last of each stretch) that begin inside a string or comment, where a marker is only text. Listed only for a text with a line
    /// that writes a region marker.
    std::vector<std::pair<int, int>> quoted{};
};

/// One place a name is written outside strings and comments.
struct NameUse
{
    enum class Kind { call, reference, type, import };
    Kind kind = Kind::reference;
    int line = 0, column = 0;   ///< 1-based, the column in bytes
    std::string qualifier;      ///< what is written before it (`ns::Parser`, `x`), "" when nothing is
    bool scoped = false;        ///< the qualifier names a scope (`::`), not a value
    std::string within;         ///< the qualified name of the innermost declaration holding it, "" at the top of the file
};

/// What a grammar sees beside the outline: where a name is written, and the comments and docstrings that describe declarations.
struct SyntaxNames
{
    std::vector<NameUse> uses;
    std::vector<std::pair<int, int>> comments, docstrings;   ///< the first and last line of each that starts its line
};

/// Select the base blocks used by identity, or add targets for a richer folded view.
enum class OutlineDetail { blocks, foldTargets };

/// The outline kinds of one provider that can carry identity (R-BLK-12).
struct IdentityKinds
{
    std::span<const std::string_view> defaults;   ///< the kinds its `OutlineDetail::blocks` outline holds, carried when a document names none for the language
    std::span<const std::string_view> optional;   ///< kinds of its fold targets a document may add (named containers, data nodes)
};

/// Which kinds of block carry identity, per language, as one document sets it. A language it does not name keeps its provider's defaults; naming no
/// kind for a language gives its files no identities.
struct IdentityPolicy
{
    std::map<std::string, std::vector<std::string>, std::less<>> kinds;
    /// How deep a language's identities go, at least 1; a language not here has no limit. A block's level is one more than the blocks around it whose
    /// kinds its provider offers, carried or not, so the choice of kinds does not move it.
    std::map<std::string, std::uint32_t, std::less<>> depth{};
    /// The languages whose blocks leave the comment lines above a declaration out of their span (spec S73, `docComments: "outside"`); a language not here keeps
    /// them inside, where they fold, move and edit with the declaration.
    std::set<std::string, std::less<>> docCommentsOutside{};
    [[nodiscard]] bool empty() const { return kinds.empty() && depth.empty() && docCommentsOutside.empty(); }
    bool operator==(const IdentityPolicy&) const = default;
};

/// Finds the blocks of one language. Contract (R-BLK-1, R-BLK-2): pure, total (any text, never throws), deterministic, linear in the text.
class OutlineProvider
{
public:
    virtual ~OutlineProvider() = default;
    /// The provider's name and version (`treesitter-python@3`): bumped whenever its output for some text changes.
    [[nodiscard]] virtual std::string name() const = 0;
    /// The outline of `text`. `language` and `provider` are filled by the provider's own name; `Languages` sets the language.
    [[nodiscard]] virtual Outline outline(std::string_view text) const = 0;
    /// Providers may add fold targets without changing their identity blocks.
    [[nodiscard]] virtual Outline outline(std::string_view text, OutlineDetail) const { return outline(text); }
    /// Fills `out` for `text`; with an empty `name`, only the comments and docstrings. False when this provider has no grammar to say with.
    [[nodiscard]] virtual bool names(std::string_view, std::string_view, SyntaxNames&) const { return false; }
    /// The places the grammar could not read, or had to invent a token at; nullopt when this provider has no grammar to say with.
    [[nodiscard]] virtual std::optional<std::size_t> syntaxErrors(std::string_view) const { return std::nullopt; }
    /// What a document's identity policy may name. A provider that declares nothing cannot be configured: all its blocks carry identity.
    [[nodiscard]] virtual IdentityKinds identityKinds() const { return {}; }
    /// Whether this is a hand-written reader that a grammar is to replace.
    [[nodiscard]] virtual bool legacy() const { return false; }
};

/// The provider registry and language detection (section 4.2). The default registry is what the library itself uses.
class Languages
{
public:
    /// Registers `provider` for `language` at `priority`; the highest priority wins, the first added breaks a tie.
    void add(std::string language, std::shared_ptr<const OutlineProvider> provider, int priority);
    /// Declares how a language is recognised: file name extensions (".py"), whole file names ("CMakeLists.txt") and interpreters named by a `#!` first line.
    void detects(const std::string& language, std::vector<std::string> extensions, std::vector<std::string> filenames = {}, std::vector<std::string> interpreters = {});
    /// A content sign: a file with `extension` whose code matches `pattern` is `language`. The pattern is space-separated tokens, each `a|b` or `$id` (any
    /// identifier), with a leading `^` for the start of a line; comments and literals are never searched. A registry's own signs are tried before the
    /// built-in ones, each set in the order added, and the first that matches wins. An unusable pattern (more than eight items) never matches.
    void sign(std::string extension, std::string language, std::string_view pattern);

    /// What a hint on an embedded region stands for: `extension` (with its dot), under which the region's content is then detected like a file's. A hint
    /// with no alias is itself read as an extension, so a fence marked `py` or `cpp` needs none; an unknown media type names nothing.
    void alias(std::string hint, std::string extension);

    /// The language of a file. The path is the hint (whole file name, then extension, then the `#!` interpreter) and the content decides: a sign of the
    /// extension may name another language, and with no hint the head of the text is read (docs/clean/block-discovery/spec.md section 3). "" when unknown.
    /// Case-sensitive, and an extension needs a non-empty stem (`.py` alone is a hidden file, not Python).
    [[nodiscard]] std::string detect(std::string_view path, std::string_view text = {}) const;
    /// The provider that serves `language`; null when none does.
    [[nodiscard]] const OutlineProvider* provider(std::string_view language) const;
    /// The outline of a file: detects its language, then asks that provider. A file no provider serves has no nodes and `support` `none`.
    [[nodiscard]] Outline outline(std::string_view path, std::string_view text,
                                  OutlineDetail detail = OutlineDetail::blocks) const;
    /// The kinds that carry identity in `language` under `policy`, sorted: the policy's, else the provider's defaults.
    [[nodiscard]] std::vector<std::string> identityKinds(std::string_view language, const IdentityPolicy& policy) const;
    /// Refuses a language no provider declares kinds for, and a kind its provider does not offer, naming it.
    [[nodiscard]] std::expected<void, std::string> validate(const IdentityPolicy& policy) const;
    /// The blocks of a file that carry identity under `policy`: with an empty policy, `outline(path, text)`. A data node is named by its path
    /// (`jobs/build/steps`), since one key repeats within a file.
    [[nodiscard]] Outline identityOutline(std::string_view path, std::string_view text, const IdentityPolicy& policy) const;
    /// The language of an embedded region from its hint and its content: the same rule as for a file.
    [[nodiscard]] std::string detectRegion(std::string_view hint, std::string_view body) const;

private:
    void readEmbedded(Outline& outline, std::string_view text, OutlineDetail detail, int depth, const IdentityPolicy* policy) const;
    [[nodiscard]] Outline read(std::string_view path, std::string_view text, OutlineDetail detail, const IdentityPolicy* policy) const;
    friend const Languages& defaultLanguages();
    bool builtins_ = false;
    struct Entry { std::string language; std::shared_ptr<const OutlineProvider> provider; int priority; };
    struct Detect { std::string language; std::vector<std::string> extensions, filenames, interpreters; };
    struct Content { std::string extension, language, pattern; };
    std::vector<Entry> entries_;
    std::vector<Detect> detects_;
    std::vector<Content> signs_;
    std::vector<std::pair<std::string, std::string>> aliases_;
};

/// The syntax errors the grammar of `path`'s language finds in `text`; nullopt for a file with no grammar. A writer compares it before and after an edit:
/// a grammar may be lenient, or not know a macro, so only a rise says the edit broke something.
[[nodiscard]] std::optional<std::size_t> syntaxErrorCount(std::string_view path, std::string_view text);

/// The built-in providers, extensions and content signs. Built once and immutable.
[[nodiscard]] const Languages& defaultLanguages();

}  // namespace sub0canvas
