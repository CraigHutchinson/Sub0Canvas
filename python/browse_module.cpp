#include "sub0canvas/view_definition.hpp"
#include "browse_session.hpp"
#include "fold_tool.hpp"

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace py = pybind11;
namespace io = sub0canvas::io;

namespace {

class BrowseFailure : public std::runtime_error
{
    using std::runtime_error::runtime_error;
};

std::string pathBytes(const py::object& path)
{
    PyObject* encoded = nullptr;
    if (!PyUnicode_FSConverter(path.ptr(), &encoded)) throw py::error_already_set();
    return py::reinterpret_steal<py::bytes>(encoded);
}

py::str pathString(std::string_view path)
{
    auto* decoded = PyUnicode_DecodeFSDefaultAndSize(path.data(), static_cast<Py_ssize_t>(path.size()));
    if (!decoded) throw py::error_already_set();
    return py::reinterpret_steal<py::str>(decoded);
}

template<class T>
T require(std::expected<T, io::BrowseError> result)
{
    if (result) return std::move(*result);
    switch (result.error()) {
    case io::BrowseError::openUnavailable: throw BrowseFailure("Repository, revision or selected Git backend unavailable");
    case io::BrowseError::invalidPath: throw std::invalid_argument("Invalid repository-relative path");
    case io::BrowseError::folderUnavailable: throw BrowseFailure("Folder unavailable at this revision");
    case io::BrowseError::cursorPastFolder: throw std::out_of_range("Cursor past end of folder");
    }
    throw BrowseFailure("Browse request failed");
}

class PythonSession
{
public:
    PythonSession(std::string repo, std::string revision, const std::string& backend)
    {
        if (backend != "auto" && backend != "cli" && backend != "libgit2")
            throw std::invalid_argument("Backend must be cli, libgit2 or auto");

        if (backend != "cli") {
#ifdef SUB0CANVAS_HAS_LIBGIT2
            auto native = io::BrowseSession::open(repo, revision, io::GitAccess::libgit2);
            if (native || backend == "libgit2") {
                session_.emplace(require(std::move(native)));
                backend_ = "libgit2";
            }
#else
            if (backend == "libgit2") throw BrowseFailure("This build has no libgit2 support");
#endif
        }
        if (!session_) {
            session_.emplace(require(io::BrowseSession::open(std::move(repo), revision)));
            backend_ = "cli";
        }
        revision_ = session_->revision();
    }

    io::BrowsePage tree(const std::string& path, std::uint64_t cursor)
    {
        const std::scoped_lock lock(mutex_);
        return require(session().tree(path, cursor));
    }

    io::BrowseFile file(const std::string& path)
    {
        const std::scoped_lock lock(mutex_);
        return require(session().file(path));
    }

    io::BrowseStats stats()
    {
        const std::scoped_lock lock(mutex_);
        return session().stats();
    }

    void close()
    {
        const std::scoped_lock lock(mutex_);
        session_.reset();
    }

    const std::string& revision() const { return revision_; }
    const std::string& backend() const { return backend_; }

private:
    io::BrowseSession& session()
    {
        if (!session_) throw BrowseFailure("Browse session is closed");
        return *session_;
    }

    std::mutex mutex_;
    std::optional<io::BrowseSession> session_;
    std::string revision_, backend_;
};

}  // namespace

PYBIND11_MODULE(_browse, module)
{
    module.doc() = "Revision-pinned Git browsing and folded views.";
    py::register_exception<BrowseFailure>(module, "BrowseError");
    module.def("evaluate_view_json", [](const std::string& request) {
        auto result = [&] {
            py::gil_scoped_release release;
            return sub0canvas::evaluateViewJson(request);
        }();
        if (!result) throw py::value_error(result.error());
        return std::move(*result);
    }, py::arg("request"));
    module.def("fold_json", [](const std::string& request) {
        auto result = [&] {
            py::gil_scoped_release release;
            return io::foldToolJson(request);
        }();
        if (!result) throw py::value_error(result.error());
        return std::move(*result);
    }, py::arg("request"), "Return structured rows and rendered text for a JSON folding request.");
    py::enum_<io::BrowseFileStatus>(module, "FileStatus")
        .value("TEXT", io::BrowseFileStatus::text)
        .value("BINARY", io::BrowseFileStatus::binary)
        .value("OVERSIZED", io::BrowseFileStatus::oversized)
        .value("UNAVAILABLE", io::BrowseFileStatus::unavailable);
    py::class_<io::BrowseEntry>(module, "TreeEntry")
        .def_property_readonly("name", [](const io::BrowseEntry& item) { return pathString(item.name); })
        .def_readonly("folder", &io::BrowseEntry::folder);
    py::class_<io::BrowsePage>(module, "TreePage")
        .def_readonly("entries", &io::BrowsePage::entries)
        .def_readonly("next", &io::BrowsePage::next);
    py::class_<io::BrowseBlock>(module, "Block")
        .def_readonly("id", &io::BrowseBlock::id)
        .def_readonly("name", &io::BrowseBlock::name)
        .def_readonly("signature", &io::BrowseBlock::signature)
        .def_property_readonly("reference", [](const io::BrowseBlock& item) { return pathString(item.reference); })   // names the file by its bytes
        .def_readonly("first", &io::BrowseBlock::first)
        .def_readonly("last", &io::BrowseBlock::last);
    py::class_<io::BrowseFile>(module, "File")
        .def_property_readonly("path", [](const io::BrowseFile& file) { return pathString(file.path); })
        .def_readonly("status", &io::BrowseFile::status)
        .def_readonly("bytes", &io::BrowseFile::bytes)
        .def_readonly("text", &io::BrowseFile::text)
        .def_readonly("blocks", &io::BrowseFile::blocks)
        .def_readonly("language", &io::BrowseFile::language)
        .def_readonly("support", &io::BrowseFile::support);
    py::class_<io::BrowseStats>(module, "BrowseStats")
        .def_readonly("git_commands", &io::BrowseStats::gitCommands)
        .def_readonly("oid_reads", &io::BrowseStats::oidReads)
        .def_readonly("path_reads", &io::BrowseStats::pathReads)
        .def_readonly("entries_listed", &io::BrowseStats::entriesListed);

    py::class_<PythonSession>(module, "BrowseSession")
        .def(py::init([](const py::object& repo, std::string revision, std::string backend) {
            auto path = pathBytes(repo);
            py::gil_scoped_release release;
            return std::make_unique<PythonSession>(std::move(path), std::move(revision), backend);
        }), py::arg("repo"), py::arg("revision") = "HEAD", py::arg("backend") = "cli")
        .def_property_readonly("revision", &PythonSession::revision)
        .def_property_readonly("backend", &PythonSession::backend)
        .def("tree", [](PythonSession& session, const py::object& path, std::uint64_t cursor) {
            const auto encoded = pathBytes(path);
            py::gil_scoped_release release;
            return session.tree(encoded, cursor);
        }, py::arg("path") = "", py::arg("cursor") = 0)
        .def("file", [](PythonSession& session, const py::object& path) {
            const auto encoded = pathBytes(path);
            py::gil_scoped_release release;
            return session.file(encoded);
        }, py::arg("path"))
        .def("stats", &PythonSession::stats, py::call_guard<py::gil_scoped_release>())
        .def("close", &PythonSession::close, py::call_guard<py::gil_scoped_release>())
        .def("__enter__", [](PythonSession& session) -> PythonSession& { return session; }, py::return_value_policy::reference_internal)
        .def("__exit__", [](PythonSession& session, const py::object&, const py::object&, const py::object&) {
            py::gil_scoped_release release;
            session.close();
        });
}
