#pragma once
/// @file edit_apply.hpp
/// `applyEdits` over texts asked for one at a time, so that a caller holding many files copies only those the reply edits.

#include <expected>
#include <functional>
#include <map>
#include <set>
#include <string>

#include "sub0canvas/outline.hpp"

namespace sub0canvas::detail {

/// The current text of a file, or null when there is none. It must stay valid until the next question.
using TextOf = std::function<const std::string*(const std::string& path)>;

/// As `applyEdits`, returning only the files the reply's edit sections name, with their new texts.
[[nodiscard]] std::expected<std::map<std::string, std::string>, std::string> applyEditsFrom(const std::string& reply, const TextOf& textOf,
                                                                                          const std::set<std::string>& allowed, const FoldEchoes& echoes = {},
                                                                                          std::size_t* echoesRemoved = nullptr);

}  // namespace sub0canvas::detail
