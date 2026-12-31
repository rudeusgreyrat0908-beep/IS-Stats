#pragma once

#include "../common/il2cpp_runtime.h"
#include "model.h"

namespace ark::is_stats {

// Lives and runs only on the game's thread. Retain no managed references between samples.
class Reader {
public:
    Snapshot sample();
private:
    il2cpp::Runtime runtime_;
    bool ready_ = false;
};

} // namespace ark::is_stats
