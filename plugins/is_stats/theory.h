#pragma once
#include "catalog.h"

namespace ark::is_stats {

inline int floor_rate(const Stage& stage, int grade) {
    constexpr int babel[] = {0,0,0,0,0,1,2,3,5,6,7,8,10,13,16,20,21,22,22};
    constexpr int sui[] = {0,0,0,0,1,2,3,4,5,6,7,10,11,12,13,15,18,21,25};
    constexpr int forest[] = {0,0,0,0,0,1,2,3,5,6,7,8,10,12,16,20,25};
    if (grade < 0) return 0;
    if (stage.topic == "rogue_4" && grade <= 18) return babel[grade];
    if (stage.topic == "rogue_5" && grade <= 18) return sui[grade];
    if (stage.topic == "rogue_6" && grade <= 16) return forest[grade];
    return 0;
}

inline int stage_floor(const Stage& s) {
    if (s.kind() == Kind::sky && s.id.ends_with("_dlc1")) return 6;
    if (s.kind() == Kind::omen || (s.topic == "rogue_5" && s.id == "ro5_dv_5")) return 5;
    // Only normal and emergency identifiers encode a regular floor. The
    // number in a boss, encounter, resident or sky ID identifies a battle.
    if (s.topic != "rogue_4" && s.topic != "rogue_5" && s.topic != "rogue_6") return 0;
    const auto& id = s.id;
    if (id.size() >= 9 && (id.substr(3, 3) == "_n_" || id.substr(3, 3) == "_e_") &&
        id[6] >= '1' && id[6] <= '7' && id[7] == '_') return id[6] - '0';
    return 0;
}

inline int effective_floor(const Stage& s, int floor) {
    if (floor <= 0) return 0;
    if (s.kind() == Kind::sky) return s.id.ends_with("_dlc1") ? 6 : std::min(floor, 5);
    return std::min(floor, 7);
}

// A declared cipher is bound to the focused node. Carry global inventory
// across a manual stage comparison, but never carry a different node's marks.
inline Run at_node(const Run& run, const Stage& s) {
    Run copy;
    copy.topic = run.topic; copy.focus = s.id;
    copy.gold = run.gold; copy.hope = run.hope;
    copy.scrap = run.scrap; copy.scrap_limit = run.scrap_limit; copy.scrap_value = run.scrap_value;
    for (auto& src : run.sources) {
        if (src.id.starts_with("node_effect_") && (run.topic != s.topic || run.focus != s.id)) continue;
        copy.sources.push_back(src);
    }
    return copy;
}

inline BonusReport preview_bonuses(const Run& run, const Stage& s) {
    if (run.in_battle || s.topic != run.topic) return {};
    if (s.id != run.focus && (s.topic == "rogue_3" || s.topic == "rogue_5"))
        return calculate(at_node(run, s), {});
    return calculate(run, {});
}

// Stage runes have already been applied to the catalogue. Only use the documented
// broad grade effects below, never apply them to a live unit.
inline Enemy preview(Enemy e, const Stage& stage, int grade, const BonusReport& report,
                     double extra_hp = 1, int floor = 0) {
    const bool elite = e.rank == 1 || e.rank == 2;
    const bool boss = e.rank == 2;
    double hp = 1, def = 1;
    if (stage.topic == "rogue_1") {
        if (grade >= 5 && elite) hp *= 1.2;
        if (grade >= 10 && (stage.elite || stage.boss)) hp *= 1.15;
    } else if (stage.topic == "rogue_2") {
        if (grade >= 5 && boss) def *= 1.15;
        if (grade >= 11 && elite) hp *= 1.2;
        if (grade >= 15 && elite) { hp *= 1.2; def *= 1.2; }
    } else if (stage.topic == "rogue_3") {
        if (grade >= 5) hp *= 1.05;
        if (grade >= 7) def *= 1.1;
        if (grade >= 8) e.incoming *= .95;
        if (grade >= 11 && boss) e.incoming *= .95;
        if (grade >= 13 && elite) e.incoming *= .95;
        if (grade >= 14) { hp *= 1.05; def *= 1.05; }
        if (grade >= 15) { hp *= 1.1; def *= 1.1; }
    } else if (stage.topic == "rogue_4") {
        if (e.name == "年代之刺" || e.name == "饮泣之刺") hp *= report.spike_hp;
        if (grade == 0) hp *= .8;
        if (grade == 1) hp *= .85;
        if (grade == 2) hp *= .9;
        if (grade >= 3 && (e.name == "饮泣之刺" || e.name == "年代之刺")) hp *= 1.2;
        if (grade >= 4 && elite) hp *= 1.2;
        if (grade >= 14 && e.id == "enemy_2081_skztxs") hp *= 1.5;
        if (grade >= 15 && e.id == "enemy_2083_skzhg") hp *= 2;
        if (grade >= 10 && elite) e.incoming *= .9;
    } else if (stage.topic == "rogue_5") {
        const bool seal = e.id == "enemy_2101_dyspll" || e.name == "便符";
        const bool special = e.id.starts_with("trap_") || seal;
        if (grade == 0) hp *= .8;
        if (grade == 1) hp *= .9;
        if (stage.kind() == Kind::sky && grade >= 0 && grade < 7) hp *= .5;
        if (grade >= 4 && !special) hp *= 1.4;
        if (grade >= 4 && seal) hp *= 1.5;
        if (grade >= 5 && e.id != "trap_222_rgdysm" && !(grade >= 14 && boss)) e.incoming *= .9;
        if (grade >= 8 && elite) { hp *= 1.2; def *= 1.2; }
        if (grade >= 13 && e.id == "trap_222_rgdysm") hp *= 1.5;
        if (grade >= 14 && boss) e.all_incoming *= .8;
        if (grade >= 15 && (e.name == "瑕" || e.name == "“瑕”")) hp *= 1.5;
        if (grade >= 16 && e.id == "enemy_2123_dyjsww") hp *= 2;
    } else if (stage.topic == "rogue_6") {
        if (grade >= 0 && grade < 4) hp *= std::array{.6, .8, .85, .9}[grade];
        if (grade >= 5) hp *= 1.3;
        if (grade >= 11 && boss) e.all_incoming *= .8;
        if (grade >= 13 && e.id == "enemy_2150_shchmr") def *= 1.5;
        if (grade >= 14 && e.id == "enemy_2148_shorbb") hp *= 2;
        if (grade >= 15 && e.id == "enemy_2137_shsdgo") hp *= 1.5;
        if (stage.kind() == Kind::resident) hp *= report.resident_hp;
    }
    if (e.name != "“饮露餐风”" && e.name != "饮露餐风" && !e.id.starts_with("trap_"))
        hp *= std::pow(1 + floor_rate(stage, grade) / 100., effective_floor(stage, floor));
    e.max_hp = e.hp = std::max(1., report.enemy_stat(e.rank, "max_hp").apply(
        report.get("enemy.max_hp").apply(e.max_hp) * hp * extra_hp));
    e.def = std::max(0., report.enemy_stat(e.rank, "def").apply(report.get("enemy.def").apply(e.def) * def));
    e.mr = report.get("enemy.magic_resistance").apply(e.mr);
    return e;
}

struct Scenario {
    float atk = 0, speed = 100, time = 1;
    float skill_atk = 0, skill_speed = 0, skill_time = 0;
    double power = 100;
    float damage = 100, duration = 15, cooldown = 30, initial = 0;
    float field_atk = 0, field_speed = 0, pierce = 0, ignore_mr = 0;
    int hits = 1, type = 0, first_frame = -1, stacks = 25;
    bool apply_stats = true, apply_damage = true, air = false, distant = false;
    bool automatic = false, indefinite = false, arts_guard = false;
    bool no_basic = false, no_skill = false;
    int basic_hits = 1;
    double basic_power = 1, talent_mr = 0;
    double talent = 0, haste = 0, arts = 0, elite_power = 1, per_stack = 0;
    double spare_shot = 0, inspiration = 0;
    bool weakness = false;
    bool chen_y3 = false;
    bool angel_x = false, angel_y = false, lord = false, silver_skill = false;

    void training(const Profile& p, int phase, int level, int trust, int potential, const Module* mod) {
        const auto& frame = p.phases.at(phase);
        auto flat = p.bonus(potential, mod);
        atk = float(frame.attack(level, trust) + flat.atk);
        time = float(frame.time);
        speed = float(frame.speed + std::round(frame.trust_speed * trust / 50.) + flat.speed);
        apply_stats = true;
        talent = haste = arts = per_stack = 0;
        elite_power = 1;
        angel_x = angel_y = false;
        const auto& branch = p.role.branch;
        lord = branch == "lord";
        arts_guard = branch == "artsprotector";
        basic_hits = branch == "sword" ? 2 : 1;
        basic_power = branch == "hunter" ? 1.2 : 1.;
        no_skill = (p.role.profession == "medic" && branch != "incantationmedic") || branch == "bard";
        no_basic = no_skill || branch == "phalanx" || branch == "librator";
        talent_mr = p.role.id == "char_350_surtr" && phase > 0 ?
            (phase == 2 ? 20 : 12) + (potential >= 5 ? 2 : 0) : 0;
        if (basic_hits == 2 && !automatic && hits == 1) hits = 2;
        chen_y3 = false;
        spare_shot = 0;
        if (branch == "reaperrange") basic_power = 1.5;
        weakness = false;
        if (p.role.id == "char_1050_chen3") {
            type = 1;
            weakness = phase >= 1;
            if (weakness) {
                haste = (phase == 2 ? 13 : 8) + (potential >= 5 ? 3 : 0);
                talent = haste / 100.;
            }
            if (mod && mod->id == "uniequip_002_chen3") haste += 8;
        } else if (p.role.id == "char_1013_chen2") {
            const int x = mod && mod->id == "uniequip_002_chen2" ? mod->level : 0;
            const int y = mod && mod->id == "uniequip_003_chen2" ? mod->level : 0;
            basic_power = x ? 1.6 : 1.5;
            if (phase >= 1) spare_shot = (phase == 1 ? .15 : x == 3 ? .25 : x == 2 ? .23 : .2)
                                      + (potential >= 5 ? .02 : 0);
            if (phase == 2) {
                chen_y3 = y == 3;
                haste = chen_y3 ? 12 : 8;
                talent = chen_y3 ? .15 : y == 2 ? .10 : 0;
            }
        } else if (p.role.id == "char_103_angel") {
            angel_x = mod && mod->id == "uniequip_002_angel";
            angel_y = mod && mod->id == "uniequip_003_angel";
            if (phase >= 1) haste = (phase == 2 ? 12 : 6) + (potential >= 3 ? 3 : 0);
            if (phase == 2) talent = .06 + (potential >= 6 ? .02 : 0) +
                (angel_x && mod->level >= 3 ? .02 : 0);
            if (angel_y && mod->level >= 2) per_stack = mod->level == 3 ? 10 : 6;
        } else if (p.role.id == "char_172_svrash" && phase >= 1) {
            talent = phase == 1 ? .05 : .10;
            if (mod && mod->id == "uniequip_002_svrash") {
                arts = .1;
                if (mod->level >= 2) {
                    talent = mod->level == 3 ? .25 : .2;
                    elite_power = mod->level == 3 ? 1.15 : 1.1;
                }
            }
            if (potential >= 5) talent += .02;
        }
    }

    void preset(const Skill& s) {
        skill_atk = float(100 * s.atk);
        skill_speed = float(s.speed);
        skill_time = float(s.time);
        power = 100 * s.scale;
        damage = 100;
        hits = s.hits;
        indefinite = s.duration < 0;
        duration = indefinite ? 30.f : float(s.duration);
        cooldown = float(s.cost);
        initial = float(s.initial);
        automatic = true;
        no_skill = false;
        silver_skill = s.name == "真银斩";
        first_frame = -1;
    }
};

struct Output {
    double atk, speed, interval, scale, per_hit, volley, dps;
    int frames;
    double extra;
};

inline Output solve(const Scenario& input, Enemy enemy, const BonusReport& report, bool skill,
                    double opening = 0, bool after = false) {
    auto stat = [&](const char* name) { return input.apply_stats ? report.get(name) : Modifier{}; };
    const double ramp = input.apply_stats ?
        (skill || after ? report.stacked_atk : report.previous_atk) : 0;
    // Pre-deployment stats establish the base for additive combat effects.
    const double base = stat("atk").apply(input.atk);
    auto a = stat("field.atk");
    a.percent += input.talent + input.field_atk / 100. + ramp + opening;
    auto speed = stat("attack_speed");
    auto time = stat("base_attack_time");
    if (skill) {
        a.percent += input.skill_atk / 100.;
        speed.flat += input.skill_speed;
        time.flat += input.skill_time;
    }
    if (skill && input.chen_y3) { a.percent += .13; speed.flat += 8; }
    if (!skill) speed.flat += stat("field.speed_idle").flat;
    const double atk = std::max(0., a.apply(base) + input.inspiration);
    const double aspd = std::clamp(speed.apply(input.speed) + input.haste + input.field_speed +
        stat("field.attack_speed").flat + (input.angel_y && !input.air ? 8 : 0), 10., 600.);
    const double seconds = time.apply(input.time) * 100. / aspd;
    const int frames = seconds > 0 ? int(std::clamp(std::round(seconds * 30. + 1e-5), 1., 1e7)) : 0;
    const double interval = frames / 30.;
    const auto penetration = [&](const char* name, const char* fixed, double value, double manual) {
        if (value <= 0) return value;
        return std::max(0., value * std::clamp(1. - stat(name).flat, 0., 1.) - stat(fixed).flat - manual);
    };
    enemy.def = penetration("def_penetrate", "def_penetrate_fixed", enemy.def,
                            input.pierce + input.per_stack * std::clamp(input.stacks, 0, 25));
    enemy.mr = penetration("magic_resist_penetrate", "magic_resist_penetrate_fixed",
                           enemy.mr, input.ignore_mr + input.talent_mr);
    auto multiplier = [&](int type) {
        double factor = enemy.all_incoming * (type == 2 ? 1 : enemy.incoming);
        if (input.apply_damage) {
            factor *= report.vulnerability(type) * report.get("damage.out").scale;
            if (type != 2) factor *= report.get("damage.block").scale * report.get("enemy.resist").scale;
            if (type == 1) factor *= report.get("damage_scale[caster]").scale;
        }
        if (skill) factor *= std::max(0.f, input.damage) / 100.;
        return factor;
    };
    int type = skill && input.arts_guard ? 1 : std::clamp(input.type, 0, 2);
    const int hits = skill ? std::clamp(input.hits, 1, 999) : input.basic_hits;
    double power = skill ? input.power / 100. : input.basic_power;
    if (skill ? input.no_skill : input.no_basic) power = 0;
    if (input.apply_damage) power *= report.get("power.out").scale;
    if (input.angel_x && input.air) power *= 1.1;
    if (input.lord && input.distant && !(skill && input.silver_skill)) power *= .8;
    if (enemy.rank == 1 || enemy.rank == 2) power *= input.elite_power;
    if (input.weakness && type != 2) {
        const double phy = estimate(atk, interval, enemy, 0, power, hits, multiplier(0)).per_hit;
        const double mag = estimate(atk, interval, enemy, 1, power, hits, multiplier(1)).per_hit;
        type = phy > mag ? 0 : 1;
    }
    const auto d = estimate(atk, interval, enemy, type, power, hits, multiplier(type));
    const double extra = estimate(atk, interval, enemy, 1, power * input.arts, 1, multiplier(1)).per_hit;
    const double volley = d.per_hit * hits + extra;
    return {atk, aspd, interval, multiplier(type), d.per_hit, volley,
            frames ? volley / interval : 0, frames, extra};
}

struct Window {
    int count = 0, first = 0;
    double total = 0, dps = 0, cycle_dps = 0, delay = 0, off = 0;
};

inline Window window(const Scenario& s, const Enemy& target, const BonusReport& buffs) {
    Window w;
    const auto out = solve(s, target, buffs, true);
    if (out.frames <= 0 || s.duration <= 0) return w;
    w.first = s.first_frame < 0 ? (out.frames - 1) / 2 : s.first_frame;
    const auto count_until = [&](double seconds) {
        const int frames = int(std::round(std::clamp(seconds, 0., 3600.) * 30));
        return frames > w.first ? 1 + (frames - w.first - 1) / out.frames : 0;
    };
    w.count = count_until(s.duration);
    // Evaluate only at effect boundaries. A 1s boost affects hits before frame 30.
    std::map<int, double> drops;
    double opening = 0;
    if (s.apply_stats) for (const auto& buff : buffs.opening) {
        opening += buff.atk;
        drops[std::min(w.count, count_until(buff.seconds))] += buff.atk;
    }
    drops[w.count] += 0;
    int done = 0;
    for (auto [until, drop] : drops) {
        if (until > done) {
            const auto segment = solve(s, target, buffs, true, opening);
            w.total += segment.volley * (until - done);
            if (!done && s.apply_damage) w.total += segment.per_hit * (buffs.first_damage - 1);
        }
        done = until;
        opening -= drop;
    }
    w.dps = w.total / s.duration;
    auto mod = [&](const char* key) { return s.apply_stats ? buffs.get(key) : Modifier{}; };
    w.off = s.cooldown;
    if (s.automatic) {
        const auto cost = mod("char_skill_cost_mul").apply(s.cooldown);
        const auto recovery = std::max(.01, 1. + mod("modify_sp_recover[normal]").flat +
                                         mod("sp_recovery_per_sec").flat);
        w.off = std::max(0., cost / recovery);
        w.delay = std::max(0., (cost - s.initial - mod("modify_sp[born]").flat -
                       mod("modify_sp[pioneer]").flat) / recovery);
    }
    auto normal = solve(s, target, buffs, false, 0, true);
    if (s.indefinite) w.off = 0;
    w.cycle_dps = (w.total + w.off * normal.dps) / (s.duration + w.off);
    return w;
}

} // namespace ark::is_stats
