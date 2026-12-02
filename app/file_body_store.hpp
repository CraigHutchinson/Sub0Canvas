#pragma once
// The directory implementation of the body seam (docs/sessions/capture-and-lifetime.md, CL2). One file a body, `<dir>/<first 2 hex>/<other 38>`, holding the
// body's own bytes (uncompressed). A body is written to a temporary name and renamed into place, so a half-written one never has its id's name.
#include "sub0canvas/body_store.hpp"

#include <filesystem>

namespace sub0canvas::app {

class FileBodyStore final : public BodyStore
{
public:
    /// `dir` is created when the first body is put.
    explicit FileBodyStore(std::filesystem::path dir) : dir_(std::move(dir)) {}

    [[nodiscard]] std::expected<std::string, std::string> put(std::string_view body) override;
    [[nodiscard]] std::optional<std::string> get(std::string_view id) const override;

private:
    [[nodiscard]] std::filesystem::path pathOf(std::string_view id) const;
    std::filesystem::path dir_;
};

}  // namespace sub0canvas::app
