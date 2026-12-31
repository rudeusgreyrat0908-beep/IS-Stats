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
};

struct Profile {
    std::string name;
    Role role;
    std::map<int, Phase> phases;
    std::vector<Skill> skills;
};

struct Stage {
    std::string topic, id, name, level;
    int variant;
    bool elite, boss;
    std::vector<Enemy> rows;
    std::string label() const {
        return name + (elite ? " · 紧急" : boss ? " · 领袖" : " · 普通") +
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
        if (!std::getline(in, line) || line != "IS_STATS_V2") throw std::runtime_error("header");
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
            if (f.size() == 3 && f[0] == "T") {
                result.trust.emplace(integer(1), integer(2));
            } else if (f.size() == 14 && f[0] == "O") {
                auto& op = result.ops[f[1]];
                op.name = f[2];
                op.role = {f[3], f[4], f[5], f[1]};
                if (integer(7) < 1 || number(10) <= 0 || number(11) <= 0) throw std::runtime_error("panel");
                op.phases[integer(6)] = {integer(7), number(8), number(9), number(10), number(11),
                                         number(12), number(13)};
            } else if (f.size() == 11 && f[0] == "K") {
                result.ops.at(f[1]).skills.push_back({integer(2), f[3], integer(4), number(5),
                    number(6), integer(7), number(8), number(9), number(10)});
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
