#pragma once

#include "damage.h"
#include "model.h"

namespace ark::is_stats {

struct Panel {
    std::string selected;
    std::uint32_t target = 0;
    int profession = 0, position = 0, damage_type = 0;
    int hits = 1;
    float multiplier = 100, damage_scale = 100;
    bool filter_role = false, hidden = false, pending_only = false;
    char relic_search[96]{}, enemy_search[96]{};

    void draw(const Snapshot& data, DamageLog& log, bool replay);
    void bonuses(const Run& run, const Operator* op);
    void damage(const Snapshot& data, DamageLog& log, const Operator* op);
    void enemies(const Snapshot& data);
};

} // namespace ark::is_stats
