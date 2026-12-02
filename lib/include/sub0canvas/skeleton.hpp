#pragma once
/// @file skeleton.hpp
/// A declared structure completed into a file that compiles. It writes code, so it belongs with replies and not with folding.

#include <string>
#include <vector>

namespace sub0canvas {

/// A skeleton the HARNESS completes (docs/CANVAS.md, "The skeleton is the harness's job"; docs/INTERVENTIONS.md row 46). The model declares the structure
/// only: the file's imports, constants and type declarations written normally, and ONE line `@@ <signature>` where each function or method belongs
/// (indented as the function will be). The harness turns every `@@` line into that function with a placeholder body that raises
/// `not implemented: <name>`, adds what the placeholders need (C++: `<stdexcept>`, and a prototype for each file-scope function so sections may call
/// each other in any order), and the result is what the compile check sees. A model that was asked for stubs and wrote bodies cannot break this:
/// there is no body for it to write.
struct SkeletonSection { std::string name, signature; };
struct Skeleton
{
    std::string text;                        ///< the complete file, every section a stub
    std::vector<SkeletonSection> sections;   ///< in file order
    std::string error;                       ///< a `@@` line that is not a signature, or the same function twice; `text` is then empty
};
[[nodiscard]] Skeleton expandSkeleton(const std::string& declared, const std::string& path);

}  // namespace sub0canvas
