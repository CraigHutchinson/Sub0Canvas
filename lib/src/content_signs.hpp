#pragma once
/// @file content_signs.hpp
/// What a file's own code says about its language (docs/clean/block-discovery/spec.md section 3). A sign is a short token pattern; the scan reads C-family lexical syntax,
/// so nothing inside a comment, a string or a character literal can match. One pass, a fixed window of tokens: linear in the text (R-BLK-2).

#include <algorithm>
#include <array>
#include <cstddef>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::detail {

/// One item of a pattern: the spellings it accepts, or any identifier.
struct SignItem
{
    std::vector<std::string> spellings;
    bool identifier = false;
};

struct Sign
{
    std::vector<SignItem> items;
    bool atLineStart = false;
};

constexpr std::size_t kSignWindow = 8;   ///< no pattern is longer

/// Space-separated items, each `a|b|c` or `$id`; a leading `^` item anchors the pattern to the start of a line. Empty when the pattern is unusable.
inline Sign parseSign(std::string_view pattern)
{
    Sign sign;
    for (const auto word : std::views::split(pattern, ' ')) {
        std::string_view item(word.begin(), word.end());
        if (item.empty()) continue;
        if (item == "^" && sign.items.empty()) {
            sign.atLineStart = true;
            continue;
        }
        SignItem parsed;
        for (const auto part : std::views::split(item, '|')) {
            const std::string_view spelling(part.begin(), part.end());
            if (spelling == "$id") parsed.identifier = true;
            else if (!spelling.empty()) parsed.spellings.emplace_back(spelling);
        }
        if (parsed.spellings.empty() && !parsed.identifier) return {};   // the item `|` or `||`: punctuation this syntax cannot name
        sign.items.push_back(std::move(parsed));
    }
    if (sign.items.size() > kSignWindow) return {};
    return sign;
}

struct Token
{
    std::string_view text;
    bool identifier = false, lineStart = false;
};

/// The code tokens of C-family text, one at a time. `::` is one token and every other punctuation mark is its own; a literal is the token `"`;
/// comments and `[[...]]` attributes (which may write `::` in C) are skipped.
class CodeTokens
{
public:
    explicit CodeTokens(std::string_view text) : text_(text) {}

    bool next(Token& token)
    {
        for (;;) {
            skipSpaceAndComments();
            if (at_ >= text_.size()) return false;
            if (text_.substr(at_).starts_with("[[")) {
                const auto end = text_.find("]]", at_ + 2);
                at_ = end == std::string_view::npos ? text_.size() : end + 2;
                continue;
            }
            break;
        }
        const auto from = at_;
        token.lineStart = lineStart_;
        token.identifier = false;
        lineStart_ = false;
        const char c = text_[at_];
        if (c == '"' || c == '\'') {
            skipQuoted(c);
            token.text = "\"";
            return true;
        }
        if (digit(c)) {   // a number, with its digit separators, so `1'000` opens no character literal
            while (at_ < text_.size() && (word(text_[at_]) || text_[at_] == '\'' || text_[at_] == '.')) ++at_;
        } else if (word(c)) {
            while (at_ < text_.size() && word(text_[at_])) ++at_;
            const auto name = text_.substr(from, at_ - from);
            if (at_ < text_.size() && text_[at_] == '"' && (name == "R" || name == "uR" || name == "UR" || name == "LR" || name == "u8R")) {
                skipRaw();
                token.text = "\"";
                return true;
            }
            token.identifier = true;
        } else if (text_.substr(at_).starts_with("::")) {
            at_ += 2;
        } else {
            ++at_;
        }
        token.text = text_.substr(from, at_ - from);
        return true;
    }

private:
    static bool digit(char c) { return c >= '0' && c <= '9'; }
    static bool word(char c) { return digit(c) || c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || static_cast<unsigned char>(c) >= 0x80; }

    void skipSpaceAndComments()
    {
        while (at_ < text_.size()) {
            const char c = text_[at_];
            if (c == '\n') {
                lineStart_ = true;
                ++at_;
            } else if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v' || c == '\\') {
                ++at_;
            } else if (text_.substr(at_).starts_with("//")) {
                at_ = std::min(text_.find('\n', at_), text_.size());
            } else if (text_.substr(at_).starts_with("/*")) {
                const auto end = text_.find("*/", at_ + 2);
                const auto stop = end == std::string_view::npos ? text_.size() : end + 2;
                if (text_.substr(at_, stop - at_).contains('\n')) lineStart_ = true;
                at_ = stop;
            } else {
                return;
            }
        }
    }

    /// A literal ends at its quote or, unterminated, at the end of its line.
    void skipQuoted(char quote)
    {
        for (++at_; at_ < text_.size() && text_[at_] != '\n'; ++at_) {
            if (text_[at_] == '\\' && at_ + 1 < text_.size()) ++at_;
            else if (text_[at_] == quote) {
                ++at_;
                return;
            }
        }
    }

    /// `R"tag( ... )tag"`, from its opening quote.
    void skipRaw()
    {
        const auto open = text_.find('(', at_);
        if (open == std::string_view::npos || open - at_ > 17) return skipQuoted('"');
        const std::string close = ")" + std::string(text_.substr(at_ + 1, open - at_ - 1)) + "\"";
        const auto end = text_.find(close, open + 1);
        at_ = end == std::string_view::npos ? text_.size() : end + close.size();
    }

    std::string_view text_;
    std::size_t at_ = 0;
    bool lineStart_ = true;
};

/// The index of the first sign in `signs` (their order is their priority) that matches anywhere in `text`, or `signs.size()`.
inline std::size_t firstSign(std::string_view text, const std::vector<const Sign*>& signs)
{
    std::size_t best = signs.size();
    if (best == 0) return best;
    std::array<Token, kSignWindow> window{};
    CodeTokens tokens(text);
    std::size_t count = 0;
    // Each sign is tested where it ENDS, so the window only ever looks back.
    const auto matches = [&](const Sign& sign) {
        const auto size = sign.items.size();
        if (size == 0 || size > count) return false;
        for (std::size_t i = 0; i < size; ++i) {
            const Token& token = window[(count - size + i) % kSignWindow];
            const SignItem& item = sign.items[i];
            if (i == 0 && sign.atLineStart && !token.lineStart) return false;
            if (!(item.identifier && token.identifier) && !std::ranges::contains(item.spellings, token.text)) return false;
        }
        return true;
    };
    Token token;
    while (best > 0 && tokens.next(token)) {
        window[count++ % kSignWindow] = token;
        for (std::size_t i = 0; i < best; ++i)
            if (matches(*signs[i])) {
                best = i;
                break;
            }
    }
    return best;
}

}  // namespace sub0canvas::detail
