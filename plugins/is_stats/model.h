#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ark::is_stats {

struct Role {
    std::string profession, position, branch, id;
    bool operator==(const Role&) const = default;
};

struct Operator {
    std::string id, name;
    Role role;
    std::string skill;
    bool deployed = false, active = false;
    // Raw values already contain pre-battle changes. Never apply the bonus list twice.
    static constexpr const char* labels[] = {"生命上限", "攻击", "防御", "法抗", "攻速"};
    std::array<double, 5> raw{}, current{};
    double interval = 0;
    int phase = -1, level = 0, favor = -1;
    int trust = -1, potential = 0, skill_index = 0, skill_rank = 0, module_level = 0;
    std::string module;
    std::array<int, 3> ranks{};
    bool skills_read = false;
    bool module_read = false;
    std::string module_source;
    bool set_module(const std::string& key, int tier, const char* source) {
        if (!key.starts_with("uniequip_") || key.starts_with("uniequip_001_")) return false;
        // Do not confuse token or unrelated template equipment with this operator.
        const auto suffix = id.find('_', 5);
        if (suffix != std::string::npos && !key.ends_with(id.substr(suffix))) return false;
        if (tier < 1 || tier > 3) {
            if (module.empty()) { module = key; module_source = source; }
            return false;
        }
        module = key; module_level = tier; module_read = true;
        module_source = source;
        return true;
    }
    bool operator==(const Operator&) const = default;
};

struct Enemy {
    std::uint32_t uid = 0;
    std::string id, name;
    int row = 0, col = 0;
    double hp = 0, max_hp = 0, def = 0, mr = 0;
    bool hidden = false;
    int level = 0, rank = 0, spawn = 0;
    double incoming = 1, all_incoming = 1;
};

struct Effect {
    std::string key;
    std::map<std::string, double> numbers;
    std::map<std::string, std::string> strings;
    // If the manager is available, only count handlers it actually instantiated.
    std::optional<int> active_layer;
    bool inactive = false;
};

struct Source {
    std::string id, name, usage;
    int layer = 1;
    std::vector<Effect> effects;
    bool owned = true;
};

struct Outside {
    std::string id, kind, name, usage, status;
    std::vector<std::string> effects;
    bool selected = false;
    int layer = -1;
};

inline std::string outside_kind(const std::string& id) {
    if (id.starts_with("node_effect_") || id.starts_with("rogue_3_totem_")) return "密文板";
    if (id.starts_with("rogue_4_fragment_F_")) return "灵感";
    if (id.starts_with("rogue_5_copper_") || id.starts_with("rogue_5_change_copper_") ||
        id.starts_with("rogue_5_gild_")) return "通宝";
    if (id.starts_with("rogue_6_feature_scrap_") || id.starts_with("rogue_6_scrap_P_")) return "加工品";
    return {};
}

struct Run {
    std::string topic;
    std::string focus, level_id, focus_zone;
    std::int64_t started = 0;
    std::string floor_source;
    std::vector<std::string> alternatives;
    std::optional<int> grade, floor;
    bool in_battle = false;
    std::optional<int> gold, hope, scrap, scrap_value, scrap_limit;
    std::vector<Source> sources;
    std::map<std::string, Operator> roster;
    std::string warning;
    std::vector<std::string> attached;
    std::vector<Outside> outside;
    bool has_inspiration = false;
};

// Zone dictionary keys are opaque. In particular zone_sky_1 and ro6_t_8
// describe a region or encounter, not a depth.
inline int map_floor(const std::string& zone) {
    if (!zone.starts_with("zone_") || zone.size() < 6 || zone[5] < '1' || zone[5] > '7') return 0;
    if (zone.size() > 6 && zone[6] != '_') return 0;
    return zone[5] - '0';
}

inline void locate(Run& run, const std::string& zone, const char* hint) {
    if (run.floor) return;
    if (int depth = map_floor(zone)) {
        run.floor = depth;
        run.floor_source = hint;
    }
}

struct Snapshot {
    Run run;
    std::map<std::string, Operator> units;
    std::vector<Enemy> enemies;
    std::vector<Operator> deployed;
    std::string error;
    bool battle = false;
};

struct Modifier {
    double flat = 0, percent = 0, scale = 1;
    double apply(double base) const { return (base + flat) * (1 + percent) * scale; }
};

enum class State { counted, mismatch, conditional, inactive, exploration, timed, triggered };
enum class Group { all, combat, panel, field, multiplier, speed, skills, enemy, deploy,
                   mechanism, explore };
Group classify(const Effect& effect);
const char* group_name(Group group);
bool belongs(const Source& src, Group group);

struct BuffWindow {
    double atk = 0, seconds = 0;
};
struct Conditions {
    // An explicit choice affects only the conditional parts of that source.
    std::map<std::string, bool> enabled;
    std::map<std::string, int> stacks;
    int radian_stacks = 0;
    int uses = 1, scrap = 0, value = 0, free_slots = 0;
    bool ammo_skills = true;
    bool special_tile = false, fresh_enemy = true;
};
struct BonusReport {
    std::map<std::string, Modifier> attributes;
    std::vector<std::vector<State>> states;
    std::vector<BuffWindow> opening;
    double stacked_atk = 0, previous_atk = 0;
    double first_damage = 1;
    double weak = 1, physical_weak = 1, arts_weak = 1;
    double ammo_atk = 0, ammo_limit = 0, ammo_speed = 0, ammo_seconds = 0, ammo_refill = 0;
    struct Switch { std::string hint; bool on; };
    std::map<std::string, Switch> switches;
    std::map<std::string, int> stack_caps;
    double vulnerability(int type) const {
        const char* name = type == 1 ? "enemy_damage_scale[mag]" :
            type == 2 ? "enemy_damage_scale[pure]" : "enemy_damage_scale[phy]";
        const auto specific = type == 0 ? physical_weak : type == 1 ? arts_weak : 1.;
        return get(name).scale * get("enemy.incoming").scale * weak * specific;
    }
    std::array<std::map<std::string, Modifier>, 3> ranked;
    Modifier enemy_stat(int rank, const std::string& key) const {
        Modifier total = get("enemy_" + key + "_down");
        if (rank >= 1 && rank <= 2 && ranked[rank].contains(key)) {
            const auto& m = ranked[rank].at(key);
            total.percent += m.percent;
            total.flat += m.flat;
        }
        return total;
    }
    double resident_hp = 1, spike_hp = 1;
    Modifier get(const std::string& key) const {
        auto it = attributes.find(key);
        return it == attributes.end() ? Modifier{} : it->second;
    }
};

// Preview sources are never replayed over a battle input.
bool add_forecast(Run& run, const Outside& row, Source source);
Source inspiration(const std::string& id);
BonusReport calculate(const Run& run, const Role& role, const Conditions& triggers = {});
const char* reason(const Effect& effect);
const char* attr_name(const std::string& key);
std::string lower(std::string s);

struct Estimate {
    double per_hit, dps;
};

// Single-target expectation, evaluated independently for every hit.
inline Estimate estimate(double attack, double interval, const Enemy& target, int type,
                         double scale, int hits, double damage_scale) {
    const double power = std::max(0., attack * scale);
    double hit = power;
    if (type == 0) hit = std::max(power * .05, power - std::max(0., target.def));
    if (type == 1) hit = power * std::max(.05, 1. - target.mr / 100.);
    hit *= damage_scale;
    return {hit, interval > 0 ? hit * hits / interval : 0};
}

} // namespace ark::is_stats
