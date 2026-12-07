#pragma once
// The file implementation of the log seam (docs/BACKBONE.md section 7, A7, A18; slice B1b). The library's `Log` is pure (R-BB-7: no file reads); this is the I/O
// that implements it, so it lives with the application and the tests that drive it, never under lib/.
//
// Format, schema `canvas-events-1` (events.ndjson): the first line is a header `{"schema":"canvas-events-1","document":"<name>","producers":{"<tool>":"<version>"}}`,
// then one event per line as `eventJson` writes it (the envelope of A22), each line ended by '\n'. A line without its '\n' is a torn write (a crash
// mid-append): it is discarded on open and the file is cut back to the last whole line, so the next append starts on a clean line. A line that is whole but
// is not an event is an error wherever it sits: a corrupt file is reported, not silently shortened. Unknown header members are kept in `header().extra`.
#include "sub0canvas/event.hpp"
#include "sub0platform/file.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace sub0canvas::app {

/// What the header of a log names. `producers` records which tool (and version) wrote events here, so a later reader can tell which reducers made them (A7).
struct FileLogHeader
{
    std::string document;                                          ///< what the events are about (a project, an attempt)
    std::vector<std::pair<std::string, std::string>> producers;    ///< tool name to version, in the order given
    std::string extra;                                             ///< header members this version does not know, as raw JSON members, kept and written back
    // The segment's lifetime (docs/sessions/capture-and-lifetime.md). A member at its default is not written, so a header without them reads the same.
    std::string scope{};                                           ///< what the segment belongs to (project, run, task, attempt); empty: not stated
    std::string retention = "record";                              ///< `class` in the file: record, artefact or scratch
    bool sealed = false;                                           ///< no more will be written: `open` refuses it, `read` does not
};

/// An append-only event log in a file. Opening an existing file reads it (discarding a torn tail); opening a missing or empty one writes the header. `append`
/// writes one line and flushes it to the operating system (not to disk: durability beyond that is the caller's policy). A failed write is not thrown from
/// `append` (the seam returns void): it sets `error()`, and nothing more is written after it. Crash atomicity (Fabric L11): `prefix` - a crash can keep
/// the first events of a batch, each whole, and the torn-tail rule drops the one cut short.
class FileLog final : public Log
{
public:
    /// Opens `path` for appending. For a new file `header` is written; for an existing one it is read and `header` is ignored (`header()` is the file's).
    /// The error names the first problem: an unreadable file, a first line that is not a canvas-events-1 header, a whole line that is not an event, a
    /// sealed log.
    [[nodiscard]] static std::expected<FileLog, std::string> open(const std::filesystem::path& path, FileLogHeader header = {});

    /// Admits a scoped writer and holds its segment lease until this handle closes.
    [[nodiscard]] static std::expected<FileLog, std::string> openScoped(const std::filesystem::path& root, std::string_view scope,
                                                                       std::string_view writer, FileLogHeader header = {});

    /// Reads a log without opening it for writing (a reader that must not touch the file): the header and every whole event.
    [[nodiscard]] static std::expected<FileLog, std::string> read(const std::filesystem::path& path);

    FileLog(FileLog&&) noexcept = default;
    FileLog& operator=(FileLog&&) noexcept = default;

    void append(const Event& e) override;
    /// Writes the events as one write, or none of them: the error says why (a read-only log, an earlier failure, an event whose JSON holds a newline, or a
    /// failed write). Only a failed write stops the log (`error()`); a refused batch leaves it usable (Fabric L7, L10).
    [[nodiscard]] std::expected<void, std::string> appendBatch(std::span<const Event> events);
    [[nodiscard]] std::vector<Event> since(std::uint64_t from) const override;
    [[nodiscard]] std::uint64_t size() const override { return offsets_.size(); }

    [[nodiscard]] const FileLogHeader& header() const { return header_; }
    [[nodiscard]] const std::filesystem::path& path() const { return path_; }
    /// Bytes of torn tail cut off when the file was opened (0: it ended on a whole line).
    [[nodiscard]] std::uint64_t tornBytes() const { return torn_; }
    /// The first write error, empty when none.
    [[nodiscard]] const std::string& error() const { return error_; }

private:
    friend class ScopeAccess;
    FileLog() = default;
    [[nodiscard]] static std::expected<FileLog, std::string> openImpl(const std::filesystem::path& path, FileLogHeader header,
                                                                     std::string_view scope);
    std::filesystem::path path_;
    FileLogHeader header_;
    std::vector<std::uint64_t> offsets_;   ///< the byte offset of each event's line, so `since(n)` seeks instead of scanning
    std::uint64_t end_ = 0;                ///< the file's length: where the next line goes
    std::uint64_t torn_ = 0;
    sub0platform::FileLock lease_;           ///< scoped writer only, released after closing the stream
    std::ofstream out_;                    ///< open for appending (empty in a read-only log)
    std::string error_;
};

/// Read scoped segment bytes, optionally requiring a sealed header and no torn tail.
[[nodiscard]] std::expected<std::vector<Event>, std::string> scopedFileLogEvents(std::string_view text, std::string_view scope, bool sealed);

/// The header line for `header`, without its newline (exposed so a test can check the bytes).
[[nodiscard]] std::string fileLogHeaderLine(const FileLogHeader& header);

}  // namespace sub0canvas::app
