#pragma once

namespace sandbox {

class Engine {
public:
    int run(int steps);

private:
    int done_ = 0;
};

}  // namespace sandbox
