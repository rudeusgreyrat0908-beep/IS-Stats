#pragma once

#include "theory.h"

namespace ark::is_stats {

struct Training {
    int phase = 0, level = 1, trust = 0, potential = 1;
    const Module* module = nullptr;
    Scenario base;
    std::array<int, 3> ranks{};
    int equipped = 0;
    bool live = false, trust_known = false, ammo = false;

    Training(const Catalog& catalog, const Profile& p, const Operator* op) {
        live = op && op->level > 0 && p.phases.contains(op->phase);
        phase = live ? op->phase : p.phases.rbegin()->first;
        level = live ? op->level : p.phases.at(phase).level;
        trust_known = live && (op->trust >= 0 || op->favor >= 0);
        trust = !live ? 50 : op->trust >= 0 ? op->trust : op->favor >= 0 ? catalog.favor(op->favor) : 0;
        potential = live && op->potential > 0 ? op->potential : 1;
        if (live) {
            equipped = op->skill_index;
            ranks = op->ranks;
            if (op->skill_index >= 1 && op->skill_index <= 3 && op->skill_rank > 0)
                ranks[op->skill_index - 1] = op->skill_rank;
            if (phase == 2) for (const auto& m : p.modules)
                if (m.id == op->module && m.level == op->module_level &&
                    (level >= m.unlock || op->module_source == "出战" || op->module_source == "场上干员")) module = &m;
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

struct CombatStats {
    std::string label;
    double hp, atk, def, mr, speed, interval, block;
};
struct Component {
    std::string label;
    int count;
    double hit, total;
};
struct DamageLine {
    std::vector<CombatStats> stats;
    std::vector<Component> parts;
    double seconds = 0, charged_total = 0;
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

inline CombatStats panel_stats(std::string label, const Phase& f, int level, int trust,
                               const Flat& flat, const Output& o, const BonusReport& b,
                               double defense = 0, double mr = 0, double hp = 0) {
    auto stat = [&](const char* key, double value, double pct = 0., double add = 0.) {
        auto field = b.get(std::string("field.") + key);
        field.percent += pct;
        field.flat += add;
        return field.apply(b.get(key).apply(value));
    };
    return {label, stat("max_hp", f.stat(f.hp, level, trust) + flat.hp, hp), o.atk,
            stat("def", f.stat(f.def, level, trust) + flat.def, defense),
            stat("magic_resistance", f.stat(f.mr, level, trust) + flat.mr, 0, mr),
            o.speed, o.interval, stat("block_cnt", f.block)};
}

inline CombatStats member_stats(std::string label, const Profile& p, const Training& t,
                                const Output& o, const BonusReport& b, const Reference* r = nullptr) {
    return panel_stats(label, p.phases.at(t.phase), t.level, t.trust, p.bonus(t.potential, t.module), o, b,
                       r ? r->def : 0, r ? r->mr : 0, r ? r->hp : 0);
}

// Each component uses the same wall clock. The first-hit multiplier never restarts
// at a phase transition. Keep deployment buffs on the original timeline.
inline Component attacks(std::string label, Scenario s, Enemy enemy, BonusReport b,
                         int units = 1, int offset = 0, bool first = true) {
    if (s.no_skill || units < 1) return {label, 0, 0, 0};
    if (!first) b.first_damage = 1;
    for (auto& timed : b.opening) timed.seconds = std::max(0., timed.seconds - offset / 30.);
    const auto w = window(s, enemy, b);
    const auto out = solve(s, enemy, b, true, opening_at(b, w.first / 30.));
    return {label, w.count * units * s.hits, w.count ? out.per_hit * b.first_damage : 0., w.total * units};
}

inline void finish(DamageLine& l, double seconds) {
    l.seconds = seconds;
    l.total = 0;
    for (const auto& part : l.parts) l.total += part.total;
    l.dps = seconds > 0 ? l.total / seconds : 0;
}

inline void crimson(DamageLine& l, const Profile& p, const Training& t, const Reference& r,
                    Enemy enemy, const BonusReport& b) {
    auto s = t.base;
    s.preset(r.skill);
    s.hits = 1;
    if (l.slot == 2) {
        // 30 Hz offline trace: slashes at 16, 28, ..., 124, respawn on 127.
        constexpr int land = 127, step = 12;
        double sum = 0;
        for (int i = 0; i < 10; ++i) {
            const auto slash = solve(s, enemy, b, true, opening_at(b, (16 + step * i) / 30.));
            if (!i) {
                l.hit = slash.per_hit * b.first_damage;
                l.stats.push_back(member_stats("斩击", p, t, slash, b));
                l.stats.back().interval = step / 30.;
            }
            sum += slash.volley + (!i ? l.hit - slash.per_hit : 0.);
        }
        l.parts.push_back({"斩击", 10, l.hit, sum});
        l.interval = step / 30.;
        l.volley = l.hit;
        s.power = 100;
        s.skill_atk = float(r.landing_atk * 100.);
        const auto normal = solve(s, enemy, b, true, opening_at(b, land / 30.));
        s.first_frame = 30 + std::max(1, int(std::round(.42 * normal.frames)));
        l.parts.push_back(attacks("落地强化普攻", s, enemy, b, 1, land, false));
        l.stats.push_back(member_stats("落地", p, t, normal, b));
        l.note = "10 斩 + " + std::to_string(l.parts.back().count) + " 次普攻";
        finish(l, land / 30. + s.duration);
        return;
    }
    s.hits = l.slot == 1 ? 2 : 3;
    const auto main = solve(s, enemy, b, true);
    l.stats.push_back(member_stats("本体", p, t, main, b));
    l.interval = main.interval;
    if (l.slot == 3) {
        auto wave = s;
        wave.hits = 1;
        const auto start = solve(wave, enemy, b, true, opening_at(b, 0));
        wave.power = 100 * std::max(r.min_power, start.atk > 0 ? enemy.hp * r.hp_ratio / start.atk : 0.);
        l.hit = l.volley = solve(wave, enemy, b, true, opening_at(b, 0)).per_hit * b.first_damage;
        l.parts.push_back({"起手剑气", 1, l.hit, l.hit});
        l.note = "剑气 + 三连击";
    } else {
        l.hits = 2;
        l.note = "二连击";
    }
    l.parts.push_back(attacks("强化普攻", s, enemy, b, 1, 0, l.slot == 1));
    if (l.slot == 1) {
        l.hit = l.parts.back().hit;
        l.volley = l.hit + solve(s, enemy, b, true, opening_at(b, (main.frames - 1) / 60.)).per_hit;
    }
    finish(l, s.duration);
}

inline void radian_bonus(Scenario& hero, const Training& t, const Run* run, const Conditions& options) {
    if (run && run->topic == "rogue_5" && t.module && t.module->id == "uniequip_003_radian" &&
        t.module->level >= 2)
        hero.arts += std::clamp(options.radian_stacks, 0, 4) * (t.module->level == 3 ? .3 : .2);
}

inline void summon_damage(DamageLine& l, const Profile& p, const Training& t, const Reference& r,
                          Enemy enemy, const BonusReport& report, const Run* run, const Conditions& choices,
                          bool basic = false) {
    const int slot = r.skill.index;
    const auto it = p.summons.find({slot, t.phase});
    if (!r.extended || it == p.summons.end()) {
        l.missing = true;
        l.note = "需更新 V5 索引";
        return;
    }
    const auto& pet = it->second;
    const auto& id = p.role.id;
    const bool arc = id == "char_4195_radian", ling = id == "char_2023_ling", mayer = id == "char_242_otter";
    const bool merge = ling && slot == 3;
    const bool burst = !basic && (ling || mayer) && slot == 2;
    const bool only_pets = id == "char_110_deepcl" || id == "char_336_folivo" ||
                           (id == "char_4140_lasher" && slot == 2);
    Flat flat;
    int mod = 0;
    int count = pet.count;
    if (t.module) {
        mod = t.module->level;
        if (auto j = t.module->tokens.find(pet.id); j != t.module->tokens.end()) flat = j->second;
        if (mod >= 2 && (t.module->id == "uniequip_002_ling" || t.module->id == "uniequip_003_mgllan"))
            ++count;
    }
    count = std::clamp(count + flat.limit, 1, 32);
    const int higher = merge ? count - 1 : 0;
    auto bs = report;
    auto bt = run ? calculate(*run, {"token", pet.position, "notchar1", pet.id}, choices) : report;
    // Only the operator casts the skill. An order to the summons is not a
    // separate activation of every operator-only relic on every token.
    bt.opening.clear();
    bt.stacked_atk = bt.previous_atk = 0;
    const bool timed = !basic && !burst && r.skill.duration > 0;
    const double sp = bs.get("char_skill_cost_mul").apply(r.skill.cost);
    const double rate = std::max(.01, 1 + bs.get("modify_sp_recover[normal]").flat +
                                        bs.get("sp_recovery_per_sec").flat);
    const double seconds = burst ? std::max(.1, sp / rate) : timed ? r.skill.duration : 30.;
    auto hero = t.base;
    radian_bonus(hero, t, run, choices);
    hero.talent += higher * .03;
    Scenario unit;
    unit.atk = float(pet.stats.attack(t.level, 0) + flat.atk);
    unit.speed = float(pet.stats.speed + flat.speed);
    unit.time = float(pet.stats.time);
    unit.type = pet.type;
    unit.no_skill = id == "char_248_mgllan" && slot == 1;
    if (id == "char_4140_lasher" && mod >= 2) unit.haste += mod == 3 ? 8 : 5;
    const auto idle = member_stats("本体", p, t, solve(hero, enemy, bs, false), bs);
    const double inspire = arc && t.phase == 2 ? (t.potential >= 5 ? .15 : .12) : 0;
    unit.inspiration = idle.atk * inspire;
    hero.duration = unit.duration = float(seconds);
    if (!basic && !burst) {
        unit.skill_atk = float(r.skill.atk * 100);
        unit.skill_speed = float(r.skill.speed);
        if (!only_pets) {
            hero.skill_atk = unit.skill_atk;
            hero.skill_speed = unit.skill_speed;
        }
        if (ling && slot == 1) unit.type = 1;
        if (arc && slot == 2) unit.hits = 3;
        if (arc && slot == 3) {
            bs.arts_weak = std::max(bs.arts_weak, r.fragile);
            bt.arts_weak = std::max(bt.arts_weak, r.fragile);
        }
    }
    // Non-skill attacks still use the idle attack speed. Use the same cooldown
    // window for the normal attacks and one cast of instant recovery skills.
    if (basic || burst || (mayer && slot == 1)) {
        hero.field_speed += float(bs.get("field.speed_idle").flat);
        unit.field_speed += float(bt.get("field.speed_idle").flat);
        bs.stacked_atk = bs.previous_atk;
        bs.opening.clear();
    }
    const auto main = solve(hero, enemy, bs, true);
    l.stats.push_back(member_stats("本体", p, t, main, bs, basic || only_pets ? nullptr : &r));
    l.parts.push_back(attacks("本体普攻", hero, enemy, bs));
    l.hit = l.parts.front().hit;
    l.volley = main.volley - main.per_hit + l.hit;
    l.interval = main.interval;
    auto group = [&](Scenario x, std::string label, int n, bool advanced) {
        if (!n) return;
        double def = basic ? 0 : r.def, hp = 0, mr = basic ? 0 : r.mr;
        if (id == "char_110_deepcl" && mod >= 2) hp += mod == 3 ? .15 : .10;
        if (advanced) {
            x.time += .8f;
            x.type = 1;
            x.talent += .8;
            def += .8;
            hp += 1;
            mr += pet.stats.stat(pet.stats.mr, t.level, 0);
        }
        label += " ×" + std::to_string(n);
        const auto o = solve(x, enemy, bt, true);
        auto st = panel_stats(label, pet.stats, t.level, 0, flat, o, bt, def, mr, hp);
        if (advanced) st.block += 2;
        st.hp += idle.hp * inspire;
        st.def += idle.def * inspire;
        l.stats.push_back(st);
        l.parts.push_back(attacks(label, x, enemy, bt, n));
    };
    group(unit, pet.name, count - higher, false);
    group(unit, "高级弦惊", higher, true);
    l.note = basic ? "S" + std::to_string(slot) + " 配置" : "";
    if (burst) {
        auto cast = [&](Scenario caster, const BonusReport& buffs, const char* name, int n) {
            caster.type = 1;
            caster.power = float(100 * r.skill.scale);
            // The burst ends the recovery window. Cast-only buffs start here.
            const auto hit = solve(caster, enemy, buffs, true, opening_at(buffs, 0)).per_hit;
            l.parts.push_back({name, n, hit, hit * n});
            return hit;
        };
        l.hit = cast(hero, report, mayer ? "引爆" : "本体技能", mayer ? count : 1);
        l.volley = mayer ? count * l.hit : l.hit + count * cast(unit, bt, "逍遥技能", count);
        l.note = "满场普攻 + 单次爆发";
    } else {
        if (!timed) l.note += " 30 秒";
        if (merge && !basic && r.pulse > 0) {
            auto aura = hero;
            aura.power = float(100 * r.skill.scale);
            // Pulse frequency does not scale with attack speed.
            const int ticks = int(std::clamp(std::floor(seconds / r.pulse + .00001), 0., 10000.));
            Component pulse{"弦惊周围法伤", count * ticks, 0, 0};
            for (int i = 1; i <= ticks; ++i) {
                auto hit = solve(aura, enemy, bs, true, opening_at(bs, i * r.pulse)).per_hit;
                if (i == 1) pulse.hit = hit;
                pulse.total += count * hit;
            }
            l.parts.push_back(pulse);
        }
        if (merge) l.note += " " + std::to_string(higher) + " 高级 + 1 初级";
        else l.note += " 本体 + " + std::to_string(count) + " 召唤物";
        if (arc && slot == 2 && !basic) l.note += " · 三弹全中";
        if (arc && slot == 3 && !basic) l.note += " · 持续法脆";
    }
    finish(l, seconds);
}

inline DamageLine skill_line(const Profile& p, const Training& t, const Reference& ref,
                             Enemy enemy, const BonusReport& report,
                             const Run* run = nullptr, const Conditions& choices = {}) {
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
    if (id == "char_1050_chen3" || p.role.branch == "summoner") {
        if (!ref.extended) {
            line.missing = true;
            line.note = "需更新 V5 索引";
        } else if (id == "char_1050_chen3") crimson(line, p, t, ref, enemy, report);
        else summon_damage(line, p, t, ref, enemy, report, run, choices);
        return line;
    }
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
    line.stats.push_back(member_stats("本体", p, t, solve(trial, enemy, report, true), report, &ref));
    if (line.ammo > 0) {
        magazine(line, trial, enemy, report, cost, line.ammo);
        line.note = std::to_string(line.ammo) + " 发";
        if (line.charged) line.note += " / 蓄力 " + std::to_string(line.charged);
        if (line.charged && line.charged != line.ammo) {
            auto full = line;
            magazine(full, trial, enemy, report, cost, line.charged);
            line.charged_dps = full.dps;
            line.charged_total = full.total;
        }
        line.seconds = line.dps > 0 ? line.total / line.dps : 0;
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
        line.seconds = trial.duration;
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
        line.total = line.volley + count * basic.volley;
        line.seconds = cycle;
        line.note = "单次循环含普攻";
        if (ref.recovery != 1 && ref.recovery != 2) {
            line.dps = out.dps;
            line.total = line.volley;
            line.seconds = out.interval;
            line.note = "强化攻击";
            line.generic = true;
        }
    } else {
        trial.duration = 30;
        auto w = window(trial, enemy, report);
        line.total = w.total;
        line.dps = w.dps;
        line.seconds = 30;
        line.note = "30 秒参考";
    }
    if (trial.no_skill) line.note = "无直接攻击";
    return line;
}

inline std::vector<DamageLine> compare_skills(const Profile& p, const Training& t,
                                              const BonusReport& report, Enemy enemy = {},
                                              const Run* run = nullptr, const Conditions& choices = {}) {
    std::vector<DamageLine> rows(1);
    auto normal = solve(t.base, enemy, report, false);
    auto& basic = rows.front();
    basic.hits = t.base.basic_hits;
    basic.hit = normal.per_hit * report.first_damage;
    basic.volley = normal.volley + basic.hit - normal.per_hit;
    basic.interval = normal.interval; basic.dps = normal.dps;
    basic.seconds = 30;
    basic.total = normal.dps * basic.seconds + basic.hit - normal.per_hit;
    basic.dps = basic.total / basic.seconds;
    basic.note = "30 秒参考";
    basic.stats.push_back(member_stats("本体", p, t, normal, report));
    if (p.role.branch == "summoner") {
        const Reference* idle = nullptr;
        for (const auto& r : p.references) {
            if (!t.unlocked(r) || r.skill.rank != t.ranks[r.skill.index - 1]) continue;
            if (!idle) idle = &r;
            if (r.skill.index == t.equipped) { idle = &r; break; }
        }
        // The passive form only depends on the slot. It is still available
        // when the roster has a known equipped slot but no mastery values.
        if (!idle) for (const auto& r : p.references) {
            if (!t.unlocked(r) || !r.extended) continue;
            if (!idle) idle = &r;
            if (r.skill.index == t.equipped) { idle = &r; break; }
        }
        if (idle) {
            basic = {};
            summon_damage(basic, p, t, *idle, enemy, report, run, choices, true);
        } else {
            basic.note = "仅本体 · 配置未读";
        }
    }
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
            rows.push_back(skill_line(p, t, *found, enemy, report, run, choices));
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
