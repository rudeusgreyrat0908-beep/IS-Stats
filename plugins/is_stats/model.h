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

struct Run {
    std::string topic;
    std::string focus, level_id;
    std::vector<std::string> alternatives;
    std::optional<int> grade, floor;
    bool in_battle = false;
    std::optional<int> gold, hope, scrap, scrap_value, scrap_limit;
    std::vector<Source> sources;
    std::map<std::string, Operator> roster;
    std::string warning;
};

struct Snapshot {
    Run run;
    std::map<std::string, Operator> units;
    std::vector<Enemy> enemies;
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
    int uses = 1, blocked = 0, scrap = 0, value = 0, free_slots = 0;
    bool first_deploy = false, on_spawn = false, evaded = false, took_hit = false;
    bool candle = false, special_tile = false, fresh_enemy = true;
};
struct BonusReport {
    std::map<std::string, Modifier> attributes;
    std::vector<std::vector<State>> states;
    std::vector<BuffWindow> opening;
    double stacked_atk = 0, previous_atk = 0;
    double first_damage = 1;
    double resident_hp = 1;
    Modifier get(const std::string& key) const {
        auto it = attributes.find(key);
        return it == attributes.end() ? Modifier{} : it->second;
    }
};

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
