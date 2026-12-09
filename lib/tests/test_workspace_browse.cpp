// R-FOLD-34–37: a headless projection of independently pinned workspace roots.
#include "workspace_browse.hpp"
#include "sub0canvas/cmake_syntax.hpp"
#include "sub0platform/testing/check.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <print>

using namespace sub0canvas::io;
namespace fs = std::filesystem;

namespace {

bool commit(const fs::path& repo)
{
    return sub0canvas::app::runGit(repo.string(), {"add", "."}).has_value()
        && sub0canvas::app::runGit(repo.string(), {"-c", "user.name=Test", "-c", "user.email=test@example.test", "commit", "--quiet", "-m", "snapshot"}).has_value();
}

bool init(const fs::path& repo, std::string_view command)
{
    fs::create_directories(repo / "src");
    std::ofstream(repo / "CMakeLists.txt") << command;
    std::ofstream(repo / "src" / "code.cpp") << "int shared() { return 1; }\n";
    return sub0canvas::app::runGit(repo.string(), {"init", "--quiet"}).has_value() && commit(repo);
}

std::vector<std::size_t> treeOrder(std::span<const WorkspaceRow> rows)
{
    std::vector<std::vector<std::size_t>> children(rows.size() + 1);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto parent = rows[i].parent.value_or(rows.size());
        CHECK(!rows[i].parent || parent < i);
        if (parent <= rows.size()) children[parent].push_back(i);
    }
    std::vector<std::size_t> order;
    const auto traverse = [&](const auto& self, std::size_t parent) -> void {
        for (const auto child : children[parent]) {
            order.push_back(child);
            self(self, child);
        }
    };
    traverse(traverse, rows.size());
    return order;
}

bool sameFile(const fs::path& first, const fs::path& second)
{
    std::error_code error;
    return fs::equivalent(first, second, error);
}

int squadDogfood(const fs::path& squad, const fs::path& canvas, const fs::path& inventory)
{
    struct ConfiguredSource { fs::path path; bool localOverride; };
    std::map<std::string, ConfiguredSource> configured;
    std::ifstream input(inventory, std::ios::binary);
    std::string line;
    constexpr std::string_view header = "workspace-cpm-1\t";
    const auto nativePath = [](std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); };
    if (!std::getline(input, line) || !line.starts_with(header) || !sameFile(squad, nativePath(std::string_view(line).substr(header.size())))) return 2;
    while (std::getline(input, line)) {
        const auto name = line.find('\t');
        const auto origin = name == line.npos ? line.npos : line.find('\t', name + 1);
        if (origin == line.npos || origin + 1 == line.size()) return 2;
        const auto source = line.substr(origin + 1);
        const bool localOverride = std::string_view(line).substr(name + 1, origin - name - 1) == "override";
        configured.emplace(line.substr(0, name), ConfiguredSource{nativePath(source), localOverride});
    }

    auto root = BrowseSession::open(squad.string(), "HEAD");
    auto dependency = BrowseSession::open(canvas.string(), "HEAD");
    if (!root || !dependency) return 2;
    const auto file = root->file("cmake/dependencies.cmake");
    if (!file || file->status != BrowseFileStatus::text) return 2;
    const auto declarations = sub0canvas::cmakeCpmDeclarations(file->text);
    const WorkspaceMountId main{"squad-build", "squad"}, dep{"squad-build", "canvas"};
    std::vector<WorkspaceDependency> links;
    for (const auto& declaration : declarations) {
        WorkspaceDependency link{declaration.name, file->path, declaration.requestedRef, declaration.first, declaration.last, {}};
        const auto source = configured.find(link.name);
        if (source != configured.end()) {
            link.localOverride = source->second.localOverride;
            if (sameFile(source->second.path, canvas)) link.target = dep;
        }
        links.push_back(std::move(link));
    }
    CHECK(std::ranges::any_of(links, [&](const auto& link) { return link.name == "Sub0Canvas" && link.target == dep; }));

    const std::array inputs{WorkspaceRoot{"squad-build", "Sub0Squad", {
        {"squad", "Sub0Squad", "Sub0Squad", std::string(root->revision()), &*root, links},
        {"canvas", "Sub0Canvas", "Sub0Canvas", std::string(dependency->revision()), &*dependency}}}};
    WorkspaceOpen open{{{{main, {}}, 0}}, {{main, "CMakeLists.txt"}, {dep, "CMakeLists.txt"}}};
    const auto before = dependency->stats();
    const auto closed = browseWorkspace(inputs, open);
    CHECK(closed && dependency->stats().gitCommands == before.gitCommands);
    open.folders.emplace(WorkspacePath{dep, {}}, 0);
    const auto shown = browseWorkspace(inputs, open);
    CHECK(shown);
    if (shown) {
        const auto ambiguous = resolveWorkspaceFile(*shown, "CMakeLists.txt");
        CHECK(!ambiguous && ambiguous.error().size() == 2);
    }
    CHECK_EQ(dependency->stats().gitCommands - before.gitCommands, std::size_t{2});
    const auto repeated = browseWorkspace(inputs, open);
    CHECK(shown && repeated && *shown == *repeated);
    std::println("Squad {} / Canvas {}: {} configured packages, {} declarations, {} visible rows",
                 root->revision(), dependency->revision(), configured.size(), links.size(), shown ? shown->size() : 0);
    return finish();
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc == 5 && std::string_view(argv[1]) == "--squad") return squadDogfood(argv[2], argv[3], argv[4]);
    if (argc != 2) return 2;
    const fs::path dir = argv[1];
    ::removeTree(dir);
    const auto a = dir / "a", b = dir / "b";
    constexpr std::string_view original =
        "CPMAddPackage(\n  NAME Dependency\n  GIT_TAG v1\n)\n"
        "CPMAddPackage(\n  NAME AlsoDependency\n  GIT_TAG v1\n)\n"
        "CPMAddPackage(\n  NAME Unresolved\n  GIT_TAG ${REV}\n)\n"
        "CPMAddPackage(\n  NAME DeclaredOnly\n  GIT_TAG main\n)\n";
    CHECK(init(a, original));
    CHECK(init(b, "function(configure)\nendfunction()\nCPMAddPackage(\n  NAME Cycle\n  GIT_TAG main\n)\n"));
    fs::create_directories(b / "wide");
    for (int i = 100; i <= 228; ++i) std::ofstream(b / "wide" / std::to_string(i)) << "message(Entry)\n";
    for (const auto* name : {"z", "z.c"}) {
        fs::create_directories(b / "wide" / name);
        std::ofstream(b / "wide" / name / "child.cmake") << "message(Source)\n";
    }
    CHECK(commit(b));
    auto primary = BrowseSession::open(a.string(), "HEAD");
    auto dependency = BrowseSession::open(b.string(), "HEAD");
    auto standalone = BrowseSession::open(a.string(), "HEAD");
    CHECK(primary && dependency && standalone);
    if (!primary || !dependency || !standalone) return finish();

    const WorkspaceMountId main{"build", "root"}, dep{"build", "dep"}, other{"standalone", "root"}, hidden{"build", "private"};
    const std::array roots{
        WorkspaceRoot{"build", "Project", {
            {"root", "Source", "repo-a", std::string(primary->revision()), &*primary, {
                {"Dependency", "CMakeLists.txt", "v1", 1, 4, dep},
                {"AlsoDependency", "CMakeLists.txt", "v1", 5, 8, dep},
                {"Unresolved", "CMakeLists.txt", {}, 9, 12, {}},
                {"DeclaredOnly", "CMakeLists.txt", "main", 13, 16, hidden, true}}},
            {"dep", "Source", "repo-b", std::string(dependency->revision()), &*dependency, {
                {"Cycle", "CMakeLists.txt", "main", 3, 6, main}}}}},
        WorkspaceRoot{"standalone", "Project", {{"root", "Source", "repo-a", std::string(standalone->revision()), &*standalone}}},
    };

    WorkspaceOpen opened{{{{main, {}}, 0}, {{hidden, {}}, 0}},
                         {{main, "CMakeLists.txt"}, {dep, "CMakeLists.txt"}, {hidden, "Secret.cmake"}}};
    const auto depBefore = dependency->stats();
    const auto primaryBefore = primary->stats();
    const auto otherBefore = standalone->stats();
    const auto closed = browseWorkspace(roots, opened);
    CHECK(closed.has_value());
    if (!closed) return finish();
    CHECK_EQ(dependency->stats().gitCommands, depBefore.gitCommands);
    CHECK_EQ(standalone->stats().gitCommands, otherBefore.gitCommands);
    CHECK_EQ(primary->stats().gitCommands - primaryBefore.gitCommands, std::size_t{2});
    CHECK_EQ(primary->stats().oidReads - primaryBefore.oidReads, std::size_t{1});
    const auto only = resolveWorkspaceFile(*closed, "CMakeLists.txt");
    CHECK(only && *only == (WorkspacePath{main, "CMakeLists.txt"}));

    opened.folders.emplace(WorkspacePath{dep, {}}, 0);
    opened.folders.emplace(WorkspacePath{other, {}}, 0);
    opened.files.insert({other, "CMakeLists.txt"});
    const auto shown = browseWorkspace(roots, opened);
    CHECK(shown.has_value());
    if (!shown) return finish();
    const auto ambiguous = resolveWorkspaceFile(*shown, "CMakeLists.txt");
    CHECK(!ambiguous);
    if (!ambiguous)
        CHECK_EQ(ambiguous.error(), (std::vector<WorkspacePath>{{main, "CMakeLists.txt"}, {dep, "CMakeLists.txt"}, {other, "CMakeLists.txt"}}));
    auto flat = std::vector<std::size_t>(shown->size());
    std::iota(flat.begin(), flat.end(), std::size_t{0});
    CHECK_EQ(treeOrder(*shown), flat);
    std::vector<WorkspaceMountId> links;
    std::vector<WorkspacePath> expanded;
    std::size_t mounts = 0;
    for (const auto& row : *shown) {
        if (row.id.kind == WorkspaceRowKind::mount) {
            ++mounts;
            CHECK(row.repository == (row.id.location.mount == dep ? "repo-b" : "repo-a"));
        }
        CHECK(row.id.location.mount != hidden);
        if (row.dependency && row.dependency->target) links.push_back(*row.dependency->target);
        if (row.dependency && row.dependency->name == "DeclaredOnly")
            CHECK(!row.dependency->target && !row.dependency->localOverride);
        if (!row.text.empty()) expanded.push_back(row.id.location);
        if (row.id.kind == WorkspaceRowKind::block) {
            CHECK(row.parent && (*shown)[*row.parent].id.location == row.id.location);
            CHECK(row.id.first > 0 && row.id.last >= row.id.first);
        } else {
            CHECK(row.id.first == 0 && row.id.last == 0);
        }
    }
    CHECK_EQ(mounts, std::size_t{3});
    CHECK_EQ(links, (std::vector<WorkspaceMountId>{dep, dep, main}));
    CHECK_EQ(expanded, (std::vector<WorkspacePath>{{main, "CMakeLists.txt"}, {dep, "CMakeLists.txt"}, {other, "CMakeLists.txt"}}));
    for (const auto& mount : {main, other}) {
        const WorkspaceRowId wanted{WorkspaceRowKind::block, {mount, "CMakeLists.txt"}, "CPMAddPackage(Dependency)", 1, 4};
        CHECK(std::ranges::count(*shown, wanted, &WorkspaceRow::id) == 1);
        CHECK(std::ranges::find_if(flat, [&](std::size_t at) { return (*shown)[at].id == wanted; }) != flat.end());
    }
    const auto parsed = sub0canvas::cmakeCpmDeclarations(
        "# CPMAddPackage(NAME Comment)\nset(example [=[CPMAddPackage(NAME Literal)]=])\n"
        "cpmaddpackage(NAME Actual GIT_TAG feature/ref)\nCPMAddPackage(NAME ${DYNAMIC} GIT_TAG ${REV})\n");
    CHECK_EQ(parsed.size(), std::size_t{2});
    if (parsed.size() == 2) {
        CHECK(parsed[0].name == "Actual" && parsed[0].requestedRef == "feature/ref" && parsed[0].first == 3 && parsed[0].last == 3);
        CHECK(parsed[1].name.empty() && parsed[1].requestedRef.empty() && parsed[1].first == 4);
    }

    std::ofstream(a / "CMakeLists.txt") << "message(CHANGED)\n";
    CHECK(commit(a));
    const auto repeated = browseWorkspace(roots, opened);
    CHECK(repeated && *repeated == *shown);

    const auto beforeWide = dependency->stats();
    WorkspaceOpen wide{{{{dep, {}}, 0}, {{dep, "wide"}, 0}}, {{dep, "wide/228"}}};
    const auto firstPage = browseWorkspace(roots, wide);
    CHECK(firstPage);
    if (firstPage) {
        const auto notListed = resolveWorkspaceFile(*firstPage, "wide/228");
        CHECK(!notListed && notListed.error().empty());
        const auto folder = std::ranges::find_if(*firstPage, [&](const auto& row) {
            return row.id.location == WorkspacePath{dep, "wide"};
        });
        CHECK(folder != firstPage->end());
        if (folder != firstPage->end()) {
            const auto first = folder + 1;
            CHECK(firstPage->end() - first >= 3);
            if (firstPage->end() - first >= 3) {
                CHECK(first[0].id.kind == WorkspaceRowKind::folder && first[0].id.location.path == "wide/z");
                CHECK(first[1].id.kind == WorkspaceRowKind::folder && first[1].id.location.path == "wide/z.c");
                CHECK(first[2].id.kind == WorkspaceRowKind::file && first[2].id.location.path == "wide/100");
            }
        }
    }
    CHECK(firstPage && std::ranges::any_of(*firstPage, [&](const auto& row) {
        return row.id.location == WorkspacePath{dep, "wide"} && row.next == 128;
    }));
    CHECK_EQ(dependency->stats().entriesListed - beforeWide.entriesListed, std::size_t{131});
    CHECK_EQ(dependency->stats().oidReads, beforeWide.oidReads);
    wide.folders.at({dep, "wide"}) = 128;
    const auto tail = browseWorkspace(roots, wide);
    CHECK(tail && std::ranges::none_of(*tail, [&](const auto& row) {
        return row.id.kind == WorkspaceRowKind::folder && row.id.location.path.starts_with("wide/");
    }));
    CHECK(tail && std::ranges::any_of(*tail, [&](const auto& row) {
        return row.id.location == WorkspacePath{dep, "wide/228"} && row.text == "message(Entry)\n";
    }));
    CHECK_EQ(dependency->stats().entriesListed - beforeWide.entriesListed, std::size_t{131});
    CHECK_EQ(dependency->stats().oidReads - beforeWide.oidReads, std::size_t{1});

    auto unavailable = roots;
    unavailable[0].mounts[1].source = nullptr;
    const auto missing = browseWorkspace(unavailable, opened);
    CHECK(missing && std::ranges::any_of(*missing, [&](const WorkspaceRow& row) {
        return row.id.kind == WorkspaceRowKind::mount && row.id.location.mount == dep && row.unavailable;
    }));

    auto duplicates = roots;
    duplicates[0].mounts[1].id = "root";
    const auto duplicateBefore = primary->stats();
    CHECK(!browseWorkspace(duplicates, opened));
    CHECK_EQ(primary->stats().gitCommands, duplicateBefore.gitCommands);
    return finish();
}
