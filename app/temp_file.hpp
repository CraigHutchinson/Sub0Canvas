#pragma once
// A temporary file holding given bytes, removed when it goes out of scope: how `runGit`'s one-directional pipe is given a standard input.
#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <system_error>

namespace sub0canvas::app {

class TempFile
{
public:
    explicit TempFile(std::string_view contents)
    {
        std::random_device random;
        std::error_code ec;
        const auto directory = std::filesystem::temp_directory_path(ec);
        if (ec) return;
        const auto path = directory / std::format("sub0canvas-{:08x}{:08x}.in", random(), random());
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        out.flush();
        if (out) path_ = path.string();
    }
    ~TempFile()
    {
        std::error_code ec;
        if (!path_.empty()) std::filesystem::remove(path_, ec);
    }
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;

    [[nodiscard]] bool ok() const { return !path_.empty(); }
    [[nodiscard]] const std::string& path() const { return path_; }

private:
    std::string path_;
};

}  // namespace sub0canvas::app
