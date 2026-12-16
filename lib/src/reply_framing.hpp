#pragma once

#include <charconv>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::detail {

enum class ReplyKind { file, edit, read };

struct ReplyFrame
{
    ReplyKind kind;
    std::string_view head, body;
    bool literal = false;
    bool wrapped = false;   ///< an EDIT whose whole body is a FILE block of its own path; `body` is what that block holds
};

inline std::string_view trimReplyField(std::string_view field)
{
    const auto first = field.find_first_not_of(" \t\r");
    if (first == field.npos) return {};
    return field.substr(first, field.find_last_not_of(" \t\r") - first + 1);
}

inline std::string_view takeReplyLine(std::string_view text, std::size_t& cursor)
{
    const auto start = cursor;
    const auto newline = text.find('\n', start);
    cursor = newline == text.npos ? text.size() : newline + 1;
    auto line = text.substr(start, (newline == text.npos ? text.size() : newline) - start);
    if (line.ends_with('\r')) line.remove_suffix(1);
    return line;
}

inline std::optional<ReplyKind> replyKind(std::string_view line)
{
    if (line.starts_with("=== FILE:")) return ReplyKind::file;
    if (line.starts_with("=== EDIT:")) return ReplyKind::edit;
    if (line.starts_with("=== READ:")) return ReplyKind::read;
    return std::nullopt;
}

/// Find a content marker at the start of a line, ignoring its indentation. Returns the marker offset.
inline std::size_t findReplyMarker(std::string_view text, std::string_view marker, std::size_t cursor = 0)
{
    if (cursor > 0 && text[cursor - 1] != '\n') {
        const auto end = text.find('\n', cursor);
        if (end == text.npos) return text.npos;
        cursor = end + 1;
    }
    while (cursor < text.size()) {
        const auto first = cursor;
        const auto line = takeReplyLine(text, cursor);
        const auto trimmed = trimReplyField(line);
        if (trimmed == marker) return first + static_cast<std::size_t>(trimmed.data() - line.data());
    }
    return text.npos;
}

/// Whether only blank lines stand between `cursor` and the next FILE header or the end of the reply.
inline bool onlyFilesFollow(std::string_view text, std::size_t cursor)
{
    while (cursor < text.size()) {
        const auto line = takeReplyLine(text, cursor);
        if (!trimReplyField(line).empty()) return replyKind(line) == ReplyKind::file;
    }
    return true;
}

/// A model sometimes writes an EDIT's new text as a FILE block: `=== FILE: <the EDIT's path> ===`, the text, `=== END FILE ===`, `=== END EDIT ===`.
/// `header` is the line after the EDIT header's and `cursor` follows it. Only that exact shape, with nothing else in the body, is read; then `body` holds the
/// inner text and `cursor` follows END EDIT.
inline bool takeWrappedFile(std::string_view text, std::string_view header, std::string_view editHead, std::size_t& cursor, std::string_view& body)
{
    if (replyKind(header) != ReplyKind::file) return false;
    auto path = trimReplyField(header.substr(9));
    if (!path.ends_with("===")) return false;
    path = trimReplyField(path.substr(0, path.size() - 3));
    if (path != editHead.substr(0, editHead.find_first_of(" \t"))) return false;
    auto at = cursor;
    while (at < text.size()) {
        const auto start = at;
        const auto line = takeReplyLine(text, at);
        if (line == "=== END FILE ===") {
            auto next = at;
            while (next < text.size()) {
                const auto after = takeReplyLine(text, next);
                if (trimReplyField(after).empty()) continue;
                if (after != "=== END EDIT ===") return false;
                body = text.substr(cursor, start - cursor);
                cursor = next;
                return true;
            }
            return false;
        }
        const auto trimmed = trimReplyField(line);
        if (replyKind(line) || line.starts_with("=== END ") || trimmed == "<<<<<<< SEARCH" || trimmed == ">>>>>>> REPLACE") return false;
    }
    return false;
}

/// Validate every block before any write and retain borrowed byte spans for its payload.
inline std::expected<std::vector<ReplyFrame>, std::string> frameReply(std::string_view text)
{
    std::vector<ReplyFrame> frames;
    std::size_t cursor = 0;
    while (cursor < text.size()) {
        const auto header = takeReplyLine(text, cursor);
        const auto kind = replyKind(header);
        if (!kind) {
            if (header.starts_with("=== END ")) return std::unexpected("reply has an unmatched end marker");
            continue;
        }
        auto head = trimReplyField(header.substr(9));
        if (!head.ends_with("===")) return std::unexpected("a reply header has no closing ===");
        head = trimReplyField(head.substr(0, head.size() - 3));
        if (head.empty()) return std::unexpected("a reply block names no path");
        if (*kind == ReplyKind::read) {
            frames.push_back({*kind, head, {}});
            continue;
        }
        auto bodyStart = cursor;
        const bool file = *kind == ReplyKind::file;
        const std::string_view endMarker = file ? "=== END FILE ===" : "=== END EDIT ===";
        if (file) {
            if (head.ends_with(" BYTES")) return std::unexpected("FILE BYTES needs a byte count");
            if (head.ends_with(" UNTIL")) return std::unexpected("FILE UNTIL needs a delimiter");
            const auto delimiterField = head.rfind(" UNTIL ");
            if (delimiterField != head.npos) {
                const auto delimiter = head.substr(delimiterField + 7);
                head = trimReplyField(head.substr(0, delimiterField));
                if (head.empty() || delimiter.empty() || delimiter.find_first_not_of(
                    "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-") != delimiter.npos)
                    return std::unexpected("invalid FILE delimiter");
                const std::string end = "=== END FILE " + std::string(delimiter) + " ===";
                bool found = false;
                while (cursor < text.size()) {
                    const auto start = cursor;
                    if (takeReplyLine(text, cursor) == end) {
                        frames.push_back({*kind, head, text.substr(bodyStart, start - bodyStart), true});
                        found = true;
                        break;
                    }
                }
                if (!found) return std::unexpected("no matching FILE delimiter '" + std::string(delimiter) + "'");
                continue;
            }
            const auto sizeField = head.rfind(" BYTES ");
            if (sizeField != head.npos) {
                const auto digits = head.substr(sizeField + 7);
                head = trimReplyField(head.substr(0, sizeField));
                std::size_t bytes = 0;
                const auto end = digits.data() + digits.size();
                const auto parsed = std::from_chars(digits.data(), end, bytes);
                if (head.empty() || parsed.ec != std::errc{} || parsed.ptr != end || bytes > text.size() - cursor)
                    return std::unexpected("invalid FILE byte count");
                const auto body = text.substr(cursor, bytes);
                cursor += bytes;
                if (!body.empty() && !body.ends_with('\n')) {
                    if (text.substr(cursor).starts_with("\r\n")) cursor += 2;
                    else if (text.substr(cursor).starts_with('\n')) ++cursor;
                    else return std::unexpected("expected a newline after the length-framed FILE payload");
                }
                if (takeReplyLine(text, cursor) != endMarker)
                    return std::unexpected("expected END FILE after the length-framed payload");
                frames.push_back({*kind, head, body, true});
                continue;
            }
        }

        bool closed = false;
        while (cursor < text.size()) {
            const auto start = cursor;
            const auto line = takeReplyLine(text, cursor);
            if (line == endMarker) {
                if (file && !onlyFilesFollow(text, cursor))
                    return std::unexpected("an unframed FILE for '" + std::string(head) + "' may be followed only by further FILE blocks: put every EDIT "
                                           "before the first FILE; use FILE BYTES for literal controls");
                frames.push_back({*kind, head, text.substr(bodyStart, start - bodyStart)});
                closed = true;
                break;
            }
            if (!file && line == header && text.substr(bodyStart, start - bodyStart).find_first_not_of(" \t\r\n") == text.npos) {
                bodyStart = cursor;   // A repeated EDIT header with no body introduces the same block.
                continue;
            }
            if (!file && text.substr(bodyStart, start - bodyStart).find_first_not_of(" \t\r\n") == text.npos) {
                std::string_view inner;
                if (takeWrappedFile(text, line, head, cursor, inner)) {
                    frames.push_back({*kind, head, inner, false, true});
                    closed = true;
                    break;
                }
            }
            if (replyKind(line) || line.starts_with("=== END "))
                return std::unexpected("a protocol marker occurs before the matching end of '" + std::string(head) +
                                       "': end each block before the next one starts, never one inside another");
            const auto trimmed = trimReplyField(line);
            if (file && (trimmed == "<<<<<<< SEARCH" || trimmed == ">>>>>>> REPLACE"))
                return std::unexpected("a plain FILE contains SEARCH framing in '" + std::string(head) + "'; use EDIT or FILE BYTES");
        }
        if (!closed) return std::unexpected("no matching end marker for '" + std::string(head) + "'");
    }
    return frames;
}

}  // namespace sub0canvas::detail
