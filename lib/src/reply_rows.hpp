#pragma once

#include "scan.hpp"
#include "sub0canvas/outline.hpp"

#include <algorithm>
#include <charconv>

namespace sub0canvas::detail {

/// Parse the whole address. LINE and AFTER name one line, while LINES can name a range.
inline bool parseEditAddress(std::string_view kind, std::string_view text, int& first, int& last)
{
    const auto decimal = [](std::string_view digits, int& number) {
        if (digits.empty() || digits.front() < '0' || digits.front() > '9') return false;
        const auto end = digits.data() + digits.size();
        const auto parsed = std::from_chars(digits.data(), end, number);
        return parsed.ec == std::errc{} && parsed.ptr == end;
    };
    const auto dash = text.find('-');
    if (dash != text.npos && kind != "LINES") return false;
    if (!decimal(text.substr(0, dash), first)) return false;
    if (dash == text.npos) last = first;
    else if (!decimal(text.substr(dash + 1), last)) return false;
    return first >= (kind == "AFTER" ? 0 : 1) && last >= first;
}

/// Strip the view's number column only when every nonblank line consistently uses that form.
inline std::string stripRenderedNumbers(std::string_view text)
{
    const auto lines = scan::splitViews(text);
    std::string stripped;
    stripped.reserve(text.size());
    for (const auto line : lines) {
        const auto column = scan::numberColumn(line);
        if (column == line.npos && line.find_first_not_of(" \t\r") != line.npos) return std::string(text);
        stripped += column == line.npos ? line : line.substr(column);
        if (line.data() + line.size() != text.data() + text.size()) stripped += '\n';
    }
    return stripped;
}

inline std::string_view echoText(std::string_view line)
{
    const auto first = line.find_first_not_of(" \t\r");
    return first == line.npos ? std::string_view{} : line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
}

inline bool matchesFoldEcho(std::string_view line, const FoldEchoes& echoes, std::string_view base = {})
{
    const auto text = echoText(line);
    if (text.empty()) return false;
    if (!echoes.contains(line) && !std::ranges::any_of(echoes, [&](const auto& echo) { return echoText(echo) == text; }))
        return false;
    return !std::ranges::any_of(scan::splitViews(base), [&](auto source) { return echoText(source) == text; });
}

struct FilteredReply
{
    std::string text;
    std::size_t removed = 0;
    bool echoOnlySection = false;
};

/// Remove only lines issued by the caller's view. A body or SEARCH/REPLACE side containing
/// solely those rows is refused because removing it could turn the reply into a deletion.
inline FilteredReply filterReplyRows(std::string_view reply, const FoldEchoes& echoes,
                                     std::string_view base = {}, bool insideEdit = false)
{
    FilteredReply out;
    if (echoes.empty()) return out;
    out.text.reserve(reply.size());
    bool hasEcho = false, hasSource = false;
    for (auto raw : scan::splitViews(reply)) {
        auto line = raw;
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (matchesFoldEcho(line, echoes, base)) {
            ++out.removed;
            hasEcho = true;
            continue;
        }
        const auto first = line.find_first_not_of(" \t");
        const auto trimmed = first == line.npos ? std::string_view{} : line.substr(first);
        const bool edit = line.starts_with("=== EDIT:") || line.starts_with("=== FILE:");
        const bool header = edit || line.starts_with("=== END ") || line.starts_with("=== READ:");
        const bool marker = insideEdit && (trimmed.starts_with("<<<<<<< SEARCH") ||
                                            trimmed.starts_with("=======") || trimmed.starts_with(">>>>>>> REPLACE"));
        if (header || marker) {
            out.echoOnlySection |= insideEdit && hasEcho && !hasSource;
            if (header) insideEdit = edit;
            hasEcho = hasSource = false;
        } else if (!trimmed.empty() && !trimmed.starts_with("```")) {
            hasSource = true;
        }
        out.text.append(raw);
        if (raw.data() + raw.size() != reply.data() + reply.size()) out.text.push_back('\n');
    }
    out.echoOnlySection |= insideEdit && hasEcho && !hasSource;
    return out;
}

}  // namespace sub0canvas::detail
