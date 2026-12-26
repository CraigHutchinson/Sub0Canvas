#pragma once
// Text scanning shared by the library's sources (internal, not installed).

#include <cctype>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::scan {

/// The offset after the displayed line number and its separator, or npos.
inline std::size_t numberColumn(std::string_view line)
{
    std::size_t i = 0;
    while (i < line.size() && line[i] == ' ') ++i;
    std::size_t d = i;
    while (d < line.size() && line[d] >= '0' && line[d] <= '9') ++d;
    if (d == i || d + 1 >= line.size() || line[d] != '|' || line[i] == '0') return line.npos;
    const char marker = line[d + 1];
    const auto width = d - i < 4 ? 4u : d - i;
    if ((d == width || i > 0) && (marker == ' ' || marker == '+')) return d + 2;
    if (i == 0 && marker == '+') return d + 2;   // a changed row may lose its left padding in a reply
    return line.npos;
}

/// How many '\n' are in `text`. Counted in bytes, a block at a time, which the compiler does many bytes at once; `std::ranges::count`, into a wide
/// integer, goes one byte at a time and was most of an edit's time. The block's length is fixed, so that no block ends in bytes counted one by one.
inline std::size_t countNewlines(std::string_view text)
{
    constexpr std::size_t kBlock = 192;   // under 256, which a byte can count, and whole vectors of 16, 32 or 64
    std::size_t newlines = 0, at = 0;
    for (; text.size() - at >= kBlock; at += kBlock) {
        const char* const block = text.data() + at;
        unsigned char here = 0;
        for (std::size_t i = 0; i < kBlock; ++i) here = static_cast<unsigned char>(here + (block[i] == '\n'));
        newlines += here;
    }
    for (; at < text.size(); ++at) newlines += text[at] == '\n';
    return newlines;
}

/// How often a byte turns up in source text, roughly: a higher number is a worse byte to look for.
inline int commonness(unsigned char c)
{
    if (c == ' ') return 4;
    if (c == '\t' || c == '\n' || std::string_view{"etaoinsr"}.find(static_cast<char>(c)) != std::string_view::npos) return 3;
    if ((c >= 'a' && c <= 'z') || std::string_view{"(),;_.=*/-\""}.find(static_cast<char>(c)) != std::string_view::npos) return 2;
    return 1;
}

/// `text.find(needle, from)`, looking for the needle's least common byte and not its first. Code to be found starts with indentation, and the standard
/// search then stops to compare at nearly every space, which was most of a SEARCH edit's time.
inline std::size_t findText(std::string_view text, std::string_view needle, std::size_t from = 0)
{
    if (needle.empty() || needle.size() > text.size()) return text.find(needle, from);
    std::size_t anchor = 0;
    for (std::size_t i = 1, best = static_cast<std::size_t>(commonness(static_cast<unsigned char>(needle[0]))); i < needle.size() && i < 64 && best > 1; ++i)
        if (const auto here = static_cast<std::size_t>(commonness(static_cast<unsigned char>(needle[i]))); here < best) {
            anchor = i;
            best = here;
        }
    const std::size_t last = text.size() - needle.size();
    for (std::size_t start = from; start <= last;) {
        const std::size_t at = text.find(needle[anchor], start + anchor);
        if (at == std::string_view::npos || at - anchor > last) break;
        start = at - anchor;
        if (std::memcmp(text.data() + start, needle.data(), needle.size()) == 0) return start;
        ++start;
    }
    return std::string_view::npos;
}

/// UTF-8's byte order mark, which some editors put before a file's text.
inline constexpr std::string_view kByteOrderMark = "\xEF\xBB\xBF";

/// The start of `text` for quoting in a message, at most `limit` bytes, ending on a character boundary and marked when there is more.
inline std::string excerpt(std::string_view text, std::size_t limit)
{
    if (text.size() <= limit) return std::string(text);
    while (limit > 0 && (static_cast<unsigned char>(text[limit]) & 0xC0) == 0x80) --limit;
    return std::string(text.substr(0, limit)) + "...";
}

/// The same lines as `splitLines`, as views into `text` (which must outlive them): no copy, no stream, one memchr per line. A CR stays; a final
/// newline gives no empty last line; an empty text gives no line.
inline std::vector<std::string_view> splitViews(std::string_view text)
{
    std::vector<std::string_view> lines;
    lines.reserve(text.size() / 32 + 1);
    std::size_t b = 0;
    while (b < text.size()) {
        const void* nl = std::memchr(text.data() + b, '\n', text.size() - b);
        const std::size_t e = nl ? static_cast<std::size_t>(static_cast<const char*>(nl) - text.data()) : text.size();
        lines.push_back(text.substr(b, e - b));
        b = e + 1;
    }
    return lines;
}

/// The lines of `text` without their '\n' (a CR stays; a final newline gives no empty last line).
inline std::vector<std::string> splitLines(const std::string& text)
{
    const auto views = splitViews(text);
    std::vector<std::string> lines;
    lines.reserve(views.size());
    for (const auto v : views) lines.emplace_back(v);
    return lines;
}

/// `lines` each followed by '\n' (the inverse of `splitLines`; no line gives an empty text).
inline std::string joinLines(const std::vector<std::string>& lines)
{
    std::string text;
    for (const auto& l : lines) { text += l; text += '\n'; }
    return text;
}

/// `c` with ASCII uppercase letters lowered (locale-independent).
constexpr char asciiLowerChar(char c)
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

/// `text` with ASCII uppercase letters lowered (locale-independent).
inline std::string asciiLower(std::string_view text)
{
    std::string out(text);
    for (char& c : out) c = asciiLowerChar(c);
    return out;
}

/// `text` without a leading UTF-8 byte order mark.
constexpr std::string_view stripBom(std::string_view text)
{
    return text.starts_with(kByteOrderMark) ? text.substr(kByteOrderMark.size()) : text;
}

/// True when `text` is non-empty and consists solely of lowercase hexadecimal digits.
constexpr bool isLowerHex(std::string_view text)
{
    if (text.empty()) return false;
    for (const char c : text)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

/// Number of lines in `text` (0 for empty text; a trailing '\n' does not add an extra line).
inline std::size_t lineCount(std::string_view text)
{
    if (text.empty()) return 0;
    return countNewlines(text) + (text.back() != '\n' ? 1 : 0);
}

/// `text` with bare '\n' converted to "\r\n", keeping existing "\r\n".
inline std::string toCrlf(std::string_view text)
{
    std::string out;
    out.reserve(text.size() + text.size() / 16);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' && (i == 0 || text[i - 1] != '\r')) out += '\r';
        out += text[i];
    }
    return out;
}

/// Next whitespace-delimited token from `text`, advancing `text` past it (empty when none remain).
inline std::string_view nextToken(std::string_view& text)
{
    constexpr std::string_view kWs = " \t\r\n\f\v";
    const auto start = text.find_first_not_of(kWs);
    if (start == std::string_view::npos) {
        text = {};
        return {};
    }
    text.remove_prefix(start);
    const auto end = text.find_first_of(kWs);
    const auto token = text.substr(0, end);
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end);
    return token;
}

/// `text` with CR and LF replaced by spaces.
inline std::string singleLine(std::string text)
{
    for (char& c : text)
        if (c == '\r' || c == '\n') c = ' ';
    return text;
}

/// `text` without leading bytes from `chars`.
inline std::string_view trimLeft(std::string_view text, std::string_view chars = " \t\r\n")
{
    const auto first = text.find_first_not_of(chars);
    return first == std::string_view::npos ? std::string_view{} : text.substr(first);
}

/// `text` without trailing bytes from `chars`.
inline std::string_view trimRight(std::string_view text, std::string_view chars = " \t\r\n")
{
    const auto last = text.find_last_not_of(chars);
    return last == std::string_view::npos ? std::string_view{} : text.substr(0, last + 1);
}

/// `text` without leading or trailing bytes from `chars`.
inline std::string_view trim(std::string_view text, std::string_view chars = " \t\r\n")
{
    return trimRight(trimLeft(text, chars), chars);
}

/// A line with its whitespace runs as one space, and no trailing space or opening brace: a block's signature.
inline std::string collapse(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        if (std::isspace(static_cast<unsigned char>(c))) { if (!out.empty() && out.back() != ' ') out += ' '; }
        else out += c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '{')) out.pop_back();
    return out;
}

/// A declaration's line, collapsed. Clipped, so that a minified file of many declarations on one line is not read once per declaration.
inline std::string signatureOf(std::string_view line) { return collapse(line.substr(0, 512)); }

/// The identifier (with `::`, `~`, `$`) just before the first '(' of a line; "" when there is none.
inline std::string nameBefore(std::string_view line)
{
    const auto paren = line.find('(');
    if (paren == std::string::npos) return {};
    std::size_t e = paren;
    while (e > 0 && std::isspace(static_cast<unsigned char>(line[e - 1]))) --e;
    std::size_t b = e;
    while (b > 0 && (std::isalnum(static_cast<unsigned char>(line[b - 1])) || line[b - 1] == '_' || line[b - 1] == ':' || line[b - 1] == '~' || line[b - 1] == '$')) --b;
    return std::string(line.substr(b, e - b));
}

/// Follows block comments, and the multi-line strings of script and Python, over one line. Quotes end with their line, so an apostrophe in prose hides nothing.
inline void trackMultiline(std::string_view line, bool script, bool python, std::string& inside)
{
    for (std::size_t i = 0; i < line.size(); ++i) {
        const std::string_view rest = line.substr(i);
        if (!inside.empty()) {
            if (rest.starts_with(inside)) {
                i += inside.size() - 1;
                inside.clear();
            } else if (inside != "*/" && line[i] == '\\') {
                ++i;
            }
        } else if (python) {
            if (rest.starts_with("\"\"\"") || rest.starts_with("'''")) {
                inside = std::string{rest.substr(0, 3)};
                i += 2;
            } else if (line[i] == '#') {
                return;
            }
        } else if (rest.starts_with("//")) {
            return;
        } else if (rest.starts_with("/*")) {
            inside = "*/";
            ++i;
        } else if (script && line[i] == '`') {
            inside = "`";
        } else if (line[i] == '"' || line[i] == '\'') {
            std::size_t j = i + 1;
            while (j < line.size() && line[j] != line[i]) j += line[j] == '\\' ? 2 : 1;
            if (j < line.size()) i = j;
        }
    }
}

}  // namespace sub0canvas::scan
