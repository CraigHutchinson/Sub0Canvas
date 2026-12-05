#pragma once
// The directory implementation of the body seam (docs/sessions/capture-and-lifetime.md, CL2). One file a body, `<dir>/<first 2 hex>/<other 38>`, holding the
// body's own bytes (uncompressed). A body is written to a temporary name and renamed into place, so a half-written one never has its id's name.
#include "sub0canvas/body_store.hpp"

#include <cstddef>
#include <filesystem>

namespace sub0canvas::app {

/// Relative path for a validated content id.
[[nodiscard]] std::filesystem::path bodyPath(std::string_view id);

class FileBodyStore final : public BodyStore
{
public:
    /// `dir` is created when the first body is put.
    explicit FileBodyStore(std::filesystem::path dir) : dir_(std::move(dir)) {}

    [[nodiscard]] std::expected<std::string, std::string> put(std::string_view body) override;
    [[nodiscard]] std::optional<std::string> get(std::string_view id) const override;
    /// Read and verify an object only when it fits the caller's memory bound.
    [[nodiscard]] std::optional<std::string> get(std::string_view id, std::size_t maxBytes) const;

private:
    std::filesystem::path dir_;
};

}  // namespace sub0canvas::app
