#pragma once

// What a folded row says (docs/FOLDING.md 4.2): enough to find a thing by name without opening it. A row of lines with no definition lists what they
// include, import or define; a file or container row lists its definitions, a type or one-line holder with its members.

#include "scan.hpp"
#include "sub0canvas/blocks.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::detail {

inline constexpr std::size_t kLineDefinitions = 3, kMaxNames = 16, kMaxMembers = 6, kMaxLineBytes = 80, kMaxNamesBytes = 240, kMaxItemBytes = 48;   // kMaxItemBytes: a prose excerpt

inline std::string_view trimmedLine(std::string_view line)
{
    if (line.starts_with(scan::kByteOrderMark)) line.remove_prefix(scan::kByteOrderMark.size());
    const auto first = line.find_first_not_of(" \t\r\n");
    return first == line.npos ? std::string_view{} : line.substr(first, line.find_last_not_of(" \t\r\n") - first + 1);
}

/// One thing lines of no definition hold: `tag` groups items that are listed together, "" for one that stands alone.
struct PlainItem { std::string tag, text; };

inline std::string_view firstWord(std::string_view text) { return text.substr(0, text.find_first_of(" \t(;")); }

inline std::string_view quoted(std::string_view text)
{
    const auto open = text.find_first_of("'\"");
    if (open == text.npos) return {};
    const auto close = text.find(text[open], open + 1);
    return close == text.npos ? std::string_view{} : text.substr(open + 1, close - open - 1);
}

/// `parts` joined by `separator` while they fit `bytes`, the rest counted: a part is written whole or not at all, and the first always is.
inline std::string joinedWhole(const std::vector<std::string>& parts, std::string_view separator, std::size_t bytes)
{
    std::string out;
    std::size_t listed = 0;
    for (; listed < parts.size() && (listed == 0 || out.size() + separator.size() + parts[listed].size() <= bytes); ++listed) {
        if (listed > 0) out += separator;
        out += parts[listed];
    }
    if (listed < parts.size()) out += std::format("{}+{} more", separator, parts.size() - listed);
    return out;
}

/// The includes, imports, defines and the like on lines `[from, to]` (1-based).
template <class Lines> void plainItems(const Lines& lines, int from, int to, std::string_view language, std::vector<PlainItem>& out)
{
    const bool c = language == "c" || language == "cpp";
    const bool python = language == "python";
    const bool script = language == "javascript" || language == "typescript" || language == "tsx";
    const auto add = [&](std::string tag, std::string_view text) {
        if (!text.empty()) out.push_back({std::move(tag), std::string(text)});
    };
    for (int number = from; number <= to; ++number) {
        const auto line = trimmedLine(lines[static_cast<std::size_t>(number - 1)]);
        if (line.empty()) continue;
        if (number == 1 && line == "---" && language == "markdown") add("", "front matter");
        else if (c && line.starts_with('#')) {
            const auto directive = trimmedLine(line.substr(1));
            const auto word = firstWord(directive);
            auto rest = trimmedLine(directive.substr(word.size()));
            rest = trimmedLine(rest.substr(0, std::min(rest.find("//"), rest.find("/*"))));
            if (word == "include") add("#include", rest.size() > 2 && (rest.front() == '<' || rest.front() == '"') ? rest.substr(1, rest.size() - 2) : rest);
            else if (word == "define") {
                const auto name = firstWord(rest);
                if (!out.empty() && out.back().text == "#if !" + std::string(name)) out.back() = {"guard", std::string(name)};
                else add("#define", name);
            } else if (word == "ifndef") add("", "#if !" + std::string(firstWord(rest)));
            else if (word == "ifdef") add("", "#if " + std::string(firstWord(rest)));
            else if (word == "if") add("", "#if " + std::string(rest));
            else if (word == "pragma" && rest == "once") add("", "#pragma once");
        } else if (c && line.starts_with("using namespace ")) add("using namespace", firstWord(line.substr(16)));
        else if (c && line.starts_with("extern \"")) add("", line.substr(0, line.find('"', 8) + 1));
        else if (python && line.starts_with("from ")) add("import", firstWord(line.substr(5)));
        else if (python && line.starts_with("import ")) add("import", line.substr(7, line.find('#') == line.npos ? line.npos : line.find('#') - 7));
        else if (python && number <= 3 && (line.starts_with("\"\"\"") || line.starts_with("'''"))) {
            auto text = trimmedLine(line.substr(3));
            if (const auto end = text.find(line.substr(0, 3)); end != text.npos) text = text.substr(0, end);
            if (!text.empty()) add("docstring", "\"" + scan::excerpt(text, kMaxItemBytes) + "\"");   // prose, quoted as an excerpt
        } else if (script && (line.starts_with("'use strict'") || line.starts_with("\"use strict\""))) add("", "'use strict'");
        else if (script && (line.starts_with("import ") || line.starts_with("} from "))) add("import", quoted(line));
        else if (script && line.starts_with("export ") && line.contains(" from ")) add("export from", quoted(line));
        else if (script && line.contains("require(")) add("import", quoted(line.substr(line.find("require("))));
    }
}

/// `#include a, b; #define X`: the items, grouped by tag in the order each tag first appears, as many whole ones as the row holds and the rest counted.
inline std::string expandedItems(const std::vector<PlainItem>& items)
{
    std::vector<std::pair<std::string, std::vector<const PlainItem*>>> groups;
    for (const auto& item : items) {
        const bool alone = item.tag.empty() || item.tag == "docstring";
        const auto at = alone ? groups.end() : std::ranges::find(groups, item.tag, [](const auto& group) -> const std::string& { return group.first; });
        if (at != groups.end()) at->second.push_back(&item);
        else groups.emplace_back(alone ? std::string{} : item.tag, std::vector{&item});
    }
    std::string out;
    std::size_t left = 0;
    for (const auto& [tag, members] : groups) {
        std::string_view before = out.empty() ? "" : "; ";
        bool opened = false;
        for (const PlainItem* item : members) {
            const std::string piece = opened ? ", " + item->text : std::string(before) + (tag.empty() ? "" : tag + " ") + item->text;
            if (left > 0 || (!out.empty() && out.size() + piece.size() > kMaxNamesBytes)) {
                ++left;
                continue;
            }
            out += piece;
            opened = true;
        }
    }
    if (left > 0) out += std::format("; +{} more", left);
    return out;
}

/// `8 #includes, #if, 4 imports`: the same items as counts, for a one-line row.
inline std::string countedItems(const std::vector<PlainItem>& items)
{
    std::vector<std::pair<std::string, int>> kinds;
    for (const auto& item : items) {
        const auto kind = !item.tag.empty() ? item.tag : item.text.starts_with("#if") ? std::string("#if") : item.text;
        const auto at = std::ranges::find(kinds, kind, &std::pair<std::string, int>::first);
        if (at != kinds.end()) ++at->second;
        else kinds.emplace_back(kind, 1);
    }
    std::vector<std::string> parts;
    for (const auto& [kind, count] : kinds) {
        if (kind == "#include" || kind == "import") parts.push_back(std::format("{} {}{}", count, kind, count == 1 ? "" : "s"));
        else if (kind == "#define" && count > 1) parts.push_back(std::format("{} #defines", count));
        else parts.push_back(kind);
    }
    return joinedWhole(parts, ", ", kMaxLineBytes);
}

struct Definition { std::string kind, name; std::string_view separator; };

/// Where `name`'s last part is first written as a word in `line`, for ordering the definitions of one line as it reads.
inline std::size_t writtenAt(std::string_view line, const Definition& one)
{
    auto leaf = std::string_view(one.name);
    if (const auto split = leaf.rfind(one.separator); !one.separator.empty() && split != leaf.npos) leaf.remove_prefix(split + one.separator.size());
    const auto word = [&](std::size_t at) { return at < line.size() && (std::isalnum(static_cast<unsigned char>(line[at])) || line[at] == '_'); };
    for (auto at = line.find(leaf); at != line.npos; at = line.find(leaf, at + 1))
        if ((at == 0 || !word(at - 1)) && !word(at + leaf.size())) return at;
    return line.size();
}

/// The definitions under `nodes` a reader could look for. A control block, namespace or access section names no scope a reader calls by one name, so
/// what it holds is listed in its place; only a type's own members are listed under it.
inline void definitions(const std::vector<OutlineNode>& nodes, std::vector<Definition>& out)
{
    for (const auto& node : nodes) {
        if (node.kind == "boilerplate") continue;
        const bool passes = node.kind == "control" || node.kind == "namespace" || node.kind == "access";
        const auto& name = node.qualifiedName.empty() ? node.name : node.qualifiedName;
        const auto from = out.size();
        if (!name.empty() && node.kind != "code" && (!passes || (node.kind == "namespace" && node.children.empty() && node.members.empty())))
            out.push_back({node.kind, name, node.separator});
        for (const auto& member : node.members)
            if (member.kind != "access" && member.kind != "boilerplate" && member.kind != "namespace" && member.kind != "control")
                out.push_back({member.kind, member.name, node.separator});
        if (!node.members.empty())
            std::stable_sort(out.begin() + static_cast<std::ptrdiff_t>(from), out.end(),
                             [&](const Definition& a, const Definition& b) { return writtenAt(node.signature, a) < writtenAt(node.signature, b); });
        if (passes || node.kind == "class" || node.kind == "struct" || node.kind == "union" || node.kind == "enum" || node.kind == "interface" ||
            node.kind == "heading")
            definitions(node.children, out);
    }
}

/// The definitions as names relative to `owner`, in source order, each holder followed by its members in braces; at most `limit` of them.
inline std::string listedNames(std::vector<Definition> all, std::string_view owner, std::size_t limit, std::size_t bytes, bool members)
{
    std::vector<Definition> distinct;
    for (auto& one : all)
        if (std::ranges::find(distinct, one.name, &Definition::name) == distinct.end()) distinct.push_back(std::move(one));
    const auto holds = [](const Definition& holder, const Definition& held) {
        return holder.kind != "namespace" && held.name.size() > holder.name.size() + holder.separator.size() && held.name.starts_with(holder.name) &&
               held.name.substr(holder.name.size()).starts_with(holder.separator);
    };
    std::vector<std::size_t> holder(distinct.size(), distinct.size());   // the nearest definition holding each, or none
    for (std::size_t i = 0; i < distinct.size(); ++i)
        for (std::size_t j = 0; j < distinct.size(); ++j)
            if (holds(distinct[j], distinct[i]) && (holder[i] == distinct.size() || distinct[j].name.size() > distinct[holder[i]].name.size())) holder[i] = j;
    const auto written = [&](const auto& self, std::size_t at) -> std::string {
        const auto& one = distinct[at];
        std::string_view name = one.name;
        const std::string_view above = holder[at] < distinct.size() ? std::string_view(distinct[holder[at]].name) : owner;
        if (!above.empty() && name.size() > above.size() && name.starts_with(above) && name.substr(above.size()).starts_with(one.separator))
            name.remove_prefix(above.size() + one.separator.size());
        std::string out(name);   // a name is what a reader asks for, so it is never cut
        if (!members) return out;
        std::size_t count = 0;
        std::string inner;
        for (std::size_t i = 0; i < distinct.size(); ++i)
            if (holder[i] == at && ++count <= kMaxMembers) inner += (inner.empty() ? "" : ", ") + self(self, i);
        if (count > kMaxMembers) inner += std::format(", +{}", count - kMaxMembers);
        return count == 0 ? out : out + "{" + inner + "}";
    };
    std::string out;
    std::size_t listed = 0, left = 0;
    for (std::size_t i = 0; i < distinct.size(); ++i) {
        if (holder[i] < distinct.size()) continue;
        const auto next = written(written, i);
        if (left == 0 && listed < limit && (listed == 0 || out.size() + next.size() + 2 <= bytes)) {
            out += (listed++ == 0 ? "" : ", ") + next;
        } else {
            ++left;
        }
    }
    if (left > 0) out += std::format(", +{} more", left);
    return out;
}

}  // namespace sub0canvas::detail
