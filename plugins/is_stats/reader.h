#pragma once

#include "../common/il2cpp_runtime.h"
#include "model.h"

namespace ark::is_stats {

// Lives and runs only on the game's thread. Retain no managed references between samples.
class Reader {
public:
    Snapshot sample(std::uint64_t battle);
private:
    il2cpp::Runtime runtime_;
    bool ready_ = false;
    std::uint64_t cached_battle_ = 0;
    Run cached_run_;
};

} // namespace ark::is_stats
