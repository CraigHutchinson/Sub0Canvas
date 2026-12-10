#include "engine.hpp"

namespace sandbox {

int Engine::run(int steps)
{
    for (int i = 0; i < steps; ++i) ++done_;
    return done_;
}

}  // namespace sandbox
