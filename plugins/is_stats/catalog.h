#pragma once

#include "model.h"
#include <charconv>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace ark::is_stats {

struct Phase {
    int level;
    double first, last, time, speed, trust_atk, trust_speed;

    std::array<double, 3> hp{}, def{}, mr{};
    int block = 0;
    double stat(const std::array<double, 3>& range, int lv, int trust) const {
        const double t = level > 1 ? (std::clamp(lv, 1, level) - 1.) / (level - 1) : 0;
        return std::round(range[0] + t * (range[1] - range[0])) + std::round(range[2] * trust / 50.);
    }
    double attack(int lv, int trust) const {
        const double t = level > 1 ? (std::clamp(lv, 1, level) - 1.) / (level - 1) : 0;
        return std::round(first + t * (last - first)) + std::round(trust_atk * trust / 50.);
    }
};

struct Skill {
    int index;
    std::string name;
    int rank;
    double atk, scale;
    int hits;
    double time, duration, cost;
    double initial = 0, speed = 0;
};

struct Reference {
    Skill skill;
    int recovery;
    std::string description;
    int phase = -1, level = 1, ammo = 0, cost = 1, charged = 0;
    double landing_atk = 0, min_power = 0, hp_ratio = 0, fragile = 0, pulse = 0;
    double def = 0, mr = 0, hp = 0;
    bool extended = false;
};

struct Flat { double atk = 0, speed = 0, hp = 0, def = 0, mr = 0; int limit = 0; };
struct Summon {
    std::string id, name, position;
    int count, type;
    Phase stats;
};
struct Module {
    std::string id, name;
    int level, unlock;
    Flat flat;
    std::string code;
    std::map<std::string, Flat> tokens;
};

struct Profile {
    std::string name;
    Role role;
    std::map<int, Phase> phases;
    std::vector<Skill> skills;
    std::vector<Reference> references;
    std::map<int, Flat> potential;
    std::vector<Module> modules;
    std::map<std::pair<int,int>, Summon> summons;
    Flat bonus(int rank, const Module* mod) const {
        Flat sum = mod ? mod->flat : Flat{};
        for (auto& [r, f] : potential) if (r <= rank) {
            sum.atk += f.atk;
            sum.speed += f.speed;
            sum.hp += f.hp;
            sum.def += f.def;
            sum.mr += f.mr;
        }
        return sum;
    }
};

enum class Kind { ordinary, sky, resident, hunt, omen };
inline const char* kind_name(Kind k) {
    switch (k) {
    case Kind::sky: return "洞内 · 岁兽残识";
    case Kind::resident: return "居民作战";
    case Kind::hunt: return "追猎";
    case Kind::omen: return "谤天等特殊作战";
    default: return "其他作战";
    }
}

struct Stage {
    std::string topic, id, name, level;
    int variant;
    bool elite, boss;
    std::vector<Enemy> rows;
    Kind kind() const {
        if (topic == "rogue_5" && id.starts_with("ro5_sv_")) return Kind::sky;
        if (topic == "rogue_5" && id.starts_with("ro5_fs_")) return Kind::omen;
        if (topic == "rogue_6") {
            for (const char* s : {"ro6_t_8", "ro6_t_8_b", "ro6_t_8_c", "ro6_t_9",
                                  "ro6_t_9_b", "ro6_t_9_c", "ro6_t_10", "ro6_t_11"})
                if (id == s) return Kind::resident;
            if (id.starts_with("ro6_c_")) return Kind::hunt;
        }
        return Kind::ordinary;
    }
    std::string label() const {
        auto prefix = kind() == Kind::ordinary ? std::string{} : std::string(kind_name(kind())) + "  ";
        return prefix + name + (elite ? " · 紧急" : boss ? " · 领袖" : " · 普通") +
               (variant ? " · 替换 " + std::to_string(variant) : "") + "   " + id;
    }
};

struct Catalog {
    std::map<int, int> trust;
    std::map<std::string, Profile> ops;
    std::vector<Stage> stages;
    std::string error;

    int favor(int points) const {
        auto it = trust.upper_bound(points);
        return it == trust.begin() ? 0 : std::clamp(std::prev(it)->second, 0, 50);
    }

    // Never automatically choose a same-name stage or another topic.
    int match(const Run& run) const {
        if (run.in_battle && !run.level_id.empty()) {
            const auto key = lower(run.level_id);
            int result = -1;
            for (int i = 0; i < static_cast<int>(stages.size()); ++i) {
                const auto& s = stages[i];
                const auto path = lower(s.level);
                if (s.topic != run.topic || (key != path && !path.ends_with("/" + key))) continue;
                if (result >= 0) return -1;
                result = i;
            }
            return result;
        }
        if (run.focus.empty()) return -1;
        for (int i = 0; i < static_cast<int>(stages.size()); ++i) {
            auto& s = stages[i];
            if (s.topic == run.topic && s.id == run.focus && !s.variant) return i;
        }
        return -1;
    }

    static Catalog parse(std::istream& in) {
        Catalog result;
        std::string line;
        std::size_t bytes = 0;
        int enemies = 0;
        if (!std::getline(in, line) || (line != "IS_STATS_V2" && line != "IS_STATS_V3" && line != "IS_STATS_V4" && line != "IS_STATS_V5")) throw std::runtime_error("header");
        while (std::getline(in, line)) {
            bytes += line.size() + 1;
            if (bytes > 16 * 1024 * 1024 || line.size() > 4096) throw std::runtime_error("size");
            std::vector<std::string> f;
            std::istringstream parts(line);
            for (std::string item; std::getline(parts, item, '\t');) f.push_back(item);
            auto number = [&](int i) {
                const auto& s = f.at(i);
                double n = 0;
                const auto* end = s.data() + s.size();
                auto p = std::from_chars(s.data(), end, n);
                if (p.ec != std::errc{} || p.ptr != end || !std::isfinite(n) || std::abs(n) > 2e9)
                    throw std::runtime_error("number");
                return n;
            };
            auto integer = [&](int i) {
                double n = number(i);
                if (std::trunc(n) != n || n < 0) throw std::runtime_error("index");
                return static_cast<int>(n);
            };
            auto extras = [&](Phase& row) {
                row.hp = {number(14), number(15), number(16)};
                row.def = {number(17), number(18), number(19)};
                row.mr = {number(20), number(21), number(22)};
                row.block = integer(23);
            };
            if (f.size() == 3 && f[0] == "T") {
                result.trust.emplace(integer(1), integer(2));
            } else if ((f.size() == 14 || f.size() == 24) && f[0] == "O") {
                auto& op = result.ops[f[1]];
                op.name = f[2];
                op.role = {f[3], f[4], f[5], f[1]};
                if (integer(7) < 1 || number(10) <= 0 || number(11) <= 0) throw std::runtime_error("panel");
                op.phases[integer(6)] = {integer(7), number(8), number(9), number(10), number(11),
                                         number(12), number(13)};
                if (f.size() == 24) extras(op.phases.at(integer(6)));
            } else if (f.size() == 24 && f[0] == "U") {
                if (integer(7) > 32 || integer(8) > 2 || integer(9) < 1 || number(12) <= 0)
                    throw std::runtime_error("summon");
                auto& row = result.ops.at(f[1]).summons[{integer(2),integer(3)}];
                row = {f[4], f[5], f[6], integer(7), integer(8),
                       {integer(9),number(10),number(11),number(12),number(13),0,0}};
                extras(row.stats);
            } else if ((f.size() == 15 || f.size() == 20 || f.size() == 28) && f[0] == "R") {
                auto& ref = result.ops.at(f[1]).references.emplace_back();
                ref.skill = {integer(2), f[4], integer(3), number(10), number(13), integer(14),
                             number(12), number(9), number(7), number(8), number(11)};
                ref.recovery = integer(6);
                ref.description = f[5];
                if (f.size() >= 20) {
                    ref.phase = integer(15); ref.level = integer(16);
                    ref.ammo = integer(17); ref.cost = integer(18); ref.charged = integer(19);
                    if (ref.phase > 2 || ref.cost < 1 || ref.ammo > 10000 || ref.charged > 10000)
                        throw std::runtime_error("skill");
                }
                if (f.size() == 28) {
                    ref.landing_atk = number(20); ref.min_power = number(21); ref.hp_ratio = number(22);
                    ref.fragile = number(23); ref.pulse = number(24); ref.def = number(25);
                    ref.mr = number(26); ref.hp = number(27); ref.extended = true;
                }
            } else if ((f.size() == 5 || f.size() == 8) && f[0] == "P") {
                result.ops.at(f[1]).potential[integer(2)] = {number(3), number(4)};
                if (f.size() == 8)
                    result.ops.at(f[1]).potential[integer(2)] = {number(3),number(4),number(5),number(6),number(7)};
            } else if ((f.size() == 8 || f.size() == 12) && f[0] == "M") {
                result.ops.at(f[1]).modules.push_back({f[2], f[4], integer(3), integer(7),
                                                       {number(5), number(6)}});
                if (f.size() == 12) {
                    auto& m = result.ops.at(f[1]).modules.back();
                    m.code = f[11]; m.flat.hp = number(8); m.flat.def = number(9); m.flat.mr = number(10);
                }
            } else if (f.size() == 9 && f[0] == "J") {
                auto& modules = result.ops.at(f[1]).modules;
                if (modules.empty() || integer(8) > 32) throw std::runtime_error("summon module");
                modules.back().tokens[f[2]] = {number(3),number(4),number(5),number(6),number(7),integer(8)};
            } else if (f.size() >= 11 && f.size() <= 13 && f[0] == "K") {
                result.ops.at(f[1]).skills.push_back({integer(2), f[3], integer(4), number(5),
                    number(6), integer(7), number(8), number(9), number(10),
                    f.size() >= 12 ? number(11) : 0, f.size() >= 13 ? number(12) : 0});
            } else if (f.size() == 8 && f[0] == "S") {
                result.stages.push_back({f[1], f[2], f[3], f[4], integer(5), integer(6) != 0, integer(7) != 0});
            } else if (f.size() == 9 && f[0] == "E" && !result.stages.empty() && number(5) > 0) {
                auto& e = result.stages.back().rows.emplace_back();
                e.id = f[1]; e.name = f[2]; e.level = integer(3); e.rank = integer(4);
                e.max_hp = e.hp = number(5);
                e.def = number(6); e.mr = number(7); e.spawn = integer(8);
                ++enemies;
            } else if (f.size() == 3 && f[0] == "END" && enemies > 0 &&
                       integer(1) == static_cast<int>(result.stages.size()) && integer(2) == enemies) {
                return result;
            } else throw std::runtime_error("row");
        }
        throw std::runtime_error("truncated");
    }

    void load(const std::filesystem::path& file) {
        std::ifstream in(file);
        if (!in) { error = "缺少 is_stats.tsv，可用导出脚本生成本地索引。"; return; }
        try { *this = parse(in); }
        catch (...) { *this = {}; error = "索引读取失败，请重新生成 is_stats.tsv。"; }
    }
};

} // namespace ark::is_stats
