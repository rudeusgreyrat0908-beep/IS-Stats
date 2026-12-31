#pragma once

#include "../damage_meter/stats.h"

#include <deque>
#include <limits>

namespace ark::is_stats {

struct Hit {
    double time, actual, calculated;
    int type;
};

struct Detail {
    std::array<std::uint64_t, 4> counts{};
    std::array<double, 4> maximum{};
    std::deque<Hit> recent;
    double last_dps(double now, double duration, double seconds) const {
        double sum = 0;
        for (auto it = recent.rbegin(); it != recent.rend(); ++it) {
            if (it->time <= now - seconds) break;
            sum += it->actual;
        }
        return duration > 0 ? sum / std::min(duration, seconds) : 0;
    }
};

struct DamageLog {
    damage_meter::BattleStats stats;
    std::map<std::string, Detail> details;
    // Selection-independent markers let the user compare all operators over one skill window.
    damage_meter::BattleStats segment;
    bool marked = false, measuring = false;

    void begin_segment() {
        segment = {};
        segment.battle = stats.battle;
        segment.game_time = segment.start_time = stats.game_time;
        marked = measuring = true;
    }

    void consume(ArkEventV1 e) {
        if (e.sequence <= stats.sequence) return;
        e.actor_id[ARK_MAX_ID - 1] = e.stage_id[ARK_MAX_ID - 1] = 0;
        if (!std::isfinite(e.game_time) || e.game_time < 0) {
            stats.sequence = e.sequence;
            stats.partial = true;
            return;
        }
        const bool start = e.kind == ARK_BATTLE_START;
        // A bounded history can begin in the middle of a battle. A gap also breaks
        // the denominator, so restart the sample at the first retained event.
        if (start || stats.battle != e.battle || !stats.battle || e.sequence != stats.sequence + 1) {
            *this = {};
            if (!start) {
                stats.battle = e.battle;
                stats.start_time = e.game_time;
                stats.partial = true;
            }
        }
        stats.consume(e);
        if (measuring) {
            segment.consume(e);
            if (stats.ended) measuring = false;
        }
        const int type = damage_meter::damage_type_index(e.damage_type);
        if (e.kind != ARK_DAMAGE || type < 0 || !e.actor_id[0] ||
            !std::isfinite(e.actual_damage) || !std::isfinite(e.calculated_damage)) return;
        auto& d = details[e.actor_id];
        ++d.counts[type];
        d.maximum[type] = std::max(d.maximum[type], std::abs(e.actual_damage));
        d.recent.push_back({stats.game_time, std::abs(e.actual_damage),
                            std::abs(e.calculated_damage), type});
        while (!d.recent.empty() && d.recent.front().time <= stats.game_time - 10)
            d.recent.pop_front();
    }
};

} // namespace ark::is_stats
