#pragma once

#include "scan.hpp"
#include "sub0canvas/outline.hpp"

namespace sub0canvas::detail {

struct FilteredReply
{
    std::string text;
    std::size_t removed = 0;
    bool echoOnlySection = false;
};

/// Remove only lines issued by the caller's view. A body or SEARCH/REPLACE side containing
/// solely those rows is refused because removing it could turn the reply into a deletion.
inline FilteredReply filterReplyRows(std::string_view reply, const FoldEchoes& echoes)
{
    FilteredReply out;
    if (echoes.empty()) return out;
    out.text.reserve(reply.size());
    bool insideEdit = false, hasEcho = false, hasSource = false;
    for (auto raw : scan::splitViews(reply)) {
        auto line = raw;
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (echoes.contains(line)) {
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
