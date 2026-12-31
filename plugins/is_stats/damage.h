#pragma once

#include "theory.h"

namespace ark::is_stats {

struct Training {
    int phase = 0, level = 1, trust = 0, potential = 1;
    const Module* module = nullptr;
    Scenario base;
    std::array<int, 3> ranks{};
    bool live = false, trust_known = false, ammo = false;

    Training(const Catalog& catalog, const Profile& p, const Operator* op) {
        live = op && op->level > 0 && p.phases.contains(op->phase);
        phase = live ? op->phase : p.phases.rbegin()->first;
        level = live ? op->level : p.phases.at(phase).level;
        trust_known = live && (op->trust >= 0 || op->favor >= 0);
        trust = !live ? 50 : op->trust >= 0 ? op->trust : op->favor >= 0 ? catalog.favor(op->favor) : 0;
        potential = live && op->potential > 0 ? op->potential : 1;
        if (live) {
            ranks = op->ranks;
            if (op->skill_index >= 1 && op->skill_index <= 3 && op->skill_rank > 0)
                ranks[op->skill_index - 1] = op->skill_rank;
            if (phase == 2) for (const auto& m : p.modules)
                if (m.id == op->module && m.level == op->module_level && level >= m.unlock) module = &m;
        }
        const auto& r = p.role;
        base.type = r.profession == "caster" || (r.profession == "support" &&
            r.branch != "craftsman" && r.branch != "supportiveranger") ||
            r.branch == "artsfghter" || r.branch == "incantationmedic" ? 1 : 0;
        base.training(p, phase, level, trust, potential, module);
        for (auto& ref : p.references) {
            if (!unlocked(ref)) continue;
            const int i = ref.skill.index - 1;
            if (!live) ranks[i] = std::max(ranks[i], ref.skill.rank);
            if (ref.skill.rank == ranks[i] && (ref.ammo || r.id == "char_1013_chen2")) ammo = true;
        }
        if (!live && p.references.empty()) for (auto& s : p.skills)
            if (s.index >= 1 && s.index <= 3) ranks[s.index-1] = std::max(ranks[s.index-1], s.rank);
    }
    bool unlocked(const Reference& ref) const {
        const int slot = ref.skill.index;
        if (slot < 1 || slot > 3) return false;
        const int unlock = ref.phase >= 0 ? ref.phase : slot - 1;
        return phase > unlock || (phase == unlock && level >= ref.level);
    }
};

struct DamageLine {
    int slot = 0, rank = 0, hits = 1, ammo = 0, charged = 0;
    std::string name = "普攻", text, note;
    double hit = 0, volley = 0, dps = 0, interval = 0, total = 0, charged_dps = 0;
    bool generic = false, missing = false;
};

inline double speed_ratio(const Scenario& base, const BonusReport& buffs) {
    return solve(base, {}, buffs, false).speed / solve(base, {}, {}, false).speed;
}

inline double opening_at(const BonusReport& report, double seconds) {
    double value = 0;
    for (auto& effect : report.opening) if (effect.seconds > seconds) value += effect.atk;
    return value;
}

// At shot i the skill is still active if fewer than N ammo batches have
// been spent in the preceding i trials. Account for the tail when a timed
// buff ends partway through a magazine. All time is counted in frames.
inline void magazine(DamageLine& line, Scenario skill, Enemy enemy, const BonusReport& report,
                     int cost, int rounds) {
    int batches = std::clamp(int(std::ceil(rounds * (1. + report.ammo_refill) / std::max(cost, 1))), 1, 1000);
    const double spare = std::clamp(skill.spare_shot, 0., .95);
    const double expected = batches / (1. - spare);
    double survival = 1, finished = std::pow(1. - spare, batches);
    double elapsed = 0, expected_time = 0, total = 0;
    const float speed = skill.skill_speed;
    for (int i = 0; i < 2048 && survival > 1e-9; ++i) {
        skill.skill_speed = speed + float(elapsed < report.ammo_seconds ? report.ammo_speed : 0);
        const auto out = solve(skill, enemy, report, true);
        if (out.frames <= 0) break;
        const double time = elapsed + ((out.frames - 1) / 2) / 30.;
        const double open = opening_at(report, time);
        double volley = 0;
        for (int j = 0; j < line.hits; ++j) {
            const double ramp = std::min(report.ammo_limit, (i * line.hits + j) * report.ammo_atk);
            const auto hit = solve(skill, enemy, report, true, open + ramp);
            const double damage = hit.per_hit * (i == 0 && j == 0 ? report.first_damage : 1.);
            if (!i && !j) line.hit = damage;
            volley += damage + (!j ? hit.extra : 0.);
        }
        if (!i) {
            line.interval = out.interval;
            line.volley = volley;
            if (report.opening.empty() && !report.ammo_atk && !report.ammo_speed && report.first_damage == 1) {
                line.total = volley * expected;
                line.dps = volley / out.interval;
                return;
            }
        }
        total += survival * volley;
        expected_time += survival * out.interval;
        elapsed += out.interval;
        if (i + 1 >= batches) {
            survival = std::max(0., survival - finished);
            finished *= spare * (i + 1) / (i + 2 - batches);
        }
    }
    line.total = total;
    line.dps = expected_time > 0 ? total / expected_time : 0;
}

inline DamageLine skill_line(const Profile& p, const Training& t, const Reference& ref,
                             Enemy enemy, const BonusReport& report) {
    DamageLine line;
    const Skill* s = &ref.skill;
    for (auto& skill : p.skills)
        if (skill.index == s->index && skill.rank == s->rank) { s = &skill; break; }
    line.slot = s->index; line.rank = s->rank; line.name = s->name;
    line.text = ref.description;
    auto contains = [&](const char* text) { return line.text.find(text) != std::string::npos; };
    Scenario trial = t.base;
    trial.preset(*s);
    const auto& id = p.role.id;
    const bool chen = id == "char_1013_chen2";
    const bool next = contains("下次攻击") || contains("下一次攻击");
    line.generic = s == &ref.skill && !chen && !(id == "char_103_angel" && line.slot == 1);
    line.ammo = ref.ammo; line.charged = ref.charged;
    int cost = ref.cost;
    if (chen) {
        // S1/S3 extend the front-row trait to all targets. S2 uses the
        // front row in this comparison. Also support the old V3 index.
        trial.power = float(100 * trial.basic_power);
        trial.hits = line.slot == 3 ? 2 : 1;
        if (!line.ammo) line.ammo = line.slot == 1 ? 4 : line.slot == 2 ? 8 : 32;
        if (line.slot == 3) cost = 2;
        if (line.slot == 2 && !line.charged) line.charged = 20;
    } else {
        if (p.role.branch == "reaperrange") trial.power *= float(trial.basic_power);
        if (trial.basic_hits == 2 && trial.hits == 1 && !next && s->duration != 0) trial.hits = 2;
        if (contains("真实伤害") && !contains("额外") && !contains("物理伤害")) trial.type = 2;
        if (contains("法术伤害") && !contains("额外") && !contains("物理") && !contains("真实伤害")) trial.type = 1;
        if (id == "char_010_chen" && line.slot == 2) trial.arts = 1;
        trial.no_skill = contains("停止攻击") || contains("不再攻击") ||
            (t.base.no_skill && !contains("伤害")) ||
            (contains("停止治疗") && !contains("伤害"));
    }
    line.hits = std::clamp(trial.hits, 1, 999);
    if (line.ammo > 0) {
        magazine(line, trial, enemy, report, cost, line.ammo);
        line.note = std::to_string(line.ammo) + " 发";
        if (line.charged) line.note += " / 蓄力 " + std::to_string(line.charged);
        if (line.charged && line.charged != line.ammo) {
            auto full = line;
            magazine(full, trial, enemy, report, cost, line.charged);
            line.charged_dps = full.dps;
        }
        if (cost > 1) line.note += " · 每击 " + std::to_string(cost) + " 发";
        return line;
    }
    auto first = solve(trial, enemy, report, true);
    const double delay = (std::max(0, first.frames - 1) / 2) / 30.;
    auto out = solve(trial, enemy, report, true, opening_at(report, next ? 0 : delay));
    line.hit = out.per_hit * report.first_damage;
    line.volley = out.volley + line.hit - out.per_hit;
    line.interval = out.interval;
    line.dps = first.dps;
    if (s->duration > 0 && !next) {
        auto w = window(trial, enemy, report);
        line.dps = w.dps;
        line.total = w.total;
        line.note = "技能期 · " + std::to_string(w.count) + " 次";
        if (!w.count) line.hit = line.volley = 0;
    } else if (next || (s->duration == 0 && (contains("造成") || contains("攻击力的")) && s->cost > 0)) {
        // One boosted strike per charge period, not one per attack interval.
        const auto basic = solve(t.base, enemy, report, false);
        const double cost = std::max(0., report.get("char_skill_cost_mul").apply(s->cost));
        const double recovery = std::max(.01, 1 + report.get("modify_sp_recover[normal]").flat +
                                                  report.get("sp_recovery_per_sec").flat);
        const double wait = ref.recovery == 2 ? std::ceil(cost) * basic.interval : cost / recovery;
        const int count = basic.interval > 0 ? int(std::clamp(next && ref.recovery == 1 ?
            std::ceil(wait / basic.interval - 1e-6) - 1 : std::floor(wait / basic.interval + 1e-6), 0., 100000.)) : 0;
        const double cycle = (next ? count * basic.interval : wait) + out.interval;
        line.dps = cycle > 0 ? (line.volley + count * basic.volley) / cycle : 0;
        line.total = line.volley;
        line.note = "含普攻循环";
        if (ref.recovery != 1 && ref.recovery != 2) {
            line.dps = out.dps;
            line.note = "强化攻击";
            line.generic = true;
        }
    } else {
        line.note = "持续攻击";
    }
    if (trial.no_skill) line.note = "无直接攻击";
    return line;
}

inline std::vector<DamageLine> compare_skills(const Profile& p, const Training& t,
                                              const BonusReport& report, Enemy enemy = {}) {
    std::vector<DamageLine> rows(1);
    auto normal = solve(t.base, enemy, report, false);
    auto& basic = rows.front();
    basic.hits = t.base.basic_hits;
    basic.hit = normal.per_hit * report.first_damage;
    basic.volley = normal.volley + basic.hit - normal.per_hit;
    basic.interval = normal.interval; basic.dps = normal.dps;
    basic.note = "持续攻击";
    for (int slot = 1; slot <= 3; ++slot) {
        int rank = t.ranks[slot-1];
        bool available = false;
        const Reference* found = nullptr;
        for (auto& ref : p.references) {
            if (ref.skill.index != slot || !t.unlocked(ref)) continue;
            available = true;
            if (ref.skill.rank == rank) { found = &ref; break; }
        }
        if (found) {
            rows.push_back(skill_line(p, t, *found, enemy, report));
        } else if (p.references.empty() && rank) {
            for (auto& s : p.skills) if (s.index == slot && s.rank == rank) {
                rows.push_back(skill_line(p, t, Reference{s, 1, ""}, enemy, report));
                break;
            }
        } else if (available && rank) {
            auto& line = rows.emplace_back();
            line.slot = slot; line.rank = rank; line.missing = true;
            line.name = "缺少此技能等级索引";
        }
    }
    return rows;
}

} // namespace ark::is_stats
