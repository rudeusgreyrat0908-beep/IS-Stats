#pragma once
#include "catalog.h"

namespace ark::is_stats {

// Stage runes have already been applied to the catalogue. Only use the documented
// broad grade effects below, never apply them to a live unit.
inline Enemy preview(Enemy e, const Stage& stage, int grade, const BonusReport& report,
                     double extra_hp = 1) {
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
        if (grade >= 4 && elite) hp *= 1.2;
        if (grade >= 10 && elite) e.incoming *= .9;
    } else if (stage.topic == "rogue_5") {
        if (grade >= 4) hp *= 1.4;
        if (grade >= 5) e.incoming *= .9;
        if (grade >= 8 && elite) { hp *= 1.2; def *= 1.2; }
        if (grade >= 14 && boss) e.incoming *= .8;
    } else if (stage.topic == "rogue_6") {
        if (grade >= 5) hp *= 1.3;
        if (grade >= 11 && boss) e.incoming *= .8;
    }
    e.max_hp = e.hp = std::max(1., report.get("enemy_max_hp_down").apply(
        report.get("enemy.max_hp").apply(e.max_hp) * hp * extra_hp));
    e.def = std::max(0., report.get("enemy_def_down").apply(report.get("enemy.def").apply(e.def) * def));
    e.mr = report.get("enemy.magic_resistance").apply(e.mr);
    return e;
}

struct Scenario {
    float atk = 0, speed = 100, time = 1;
    float skill_atk = 0, skill_speed = 0, skill_time = 0;
    float power = 100, damage = 100, duration = 15, cooldown = 30;
    int hits = 1, type = 0;
    bool apply_stats = true, apply_damage = true;

    void preset(const Skill& s) {
        skill_atk = float(100 * s.atk);
        skill_speed = 0;
        skill_time = float(s.time);
        power = float(100 * s.scale);
        damage = 100;
        hits = s.hits;
        type = 0;
        duration = float(s.duration);
        cooldown = float(s.cost);
    }
};

struct Output {
    double atk, speed, interval, scale, per_hit, volley, dps;
};

inline Output solve(const Scenario& input, const Enemy& enemy, const BonusReport& report, bool skill) {
    auto stat = [&](const char* name) { return input.apply_stats ? report.get(name) : Modifier{}; };
    auto a = stat("atk");
    auto speed = stat("attack_speed");
    auto time = stat("base_attack_time");
    if (skill) {
        a.percent += input.skill_atk / 100.;
        speed.flat += input.skill_speed;
        time.flat += input.skill_time;
    }
    double atk = std::max(0., a.apply(input.atk));
    double aspd = std::clamp(speed.apply(input.speed), 10., 600.);
    double interval = time.apply(input.time) * 100. / aspd;
    static const char* damage_keys[] = {"enemy_damage_scale[phy]", "enemy_damage_scale[mag]",
                                        "enemy_damage_scale[pure]"};
    const int type = std::clamp(input.type, 0, 2);
    double factor = type == 2 ? 1 : enemy.incoming;
    if (input.apply_damage) factor *= report.get(damage_keys[type]).scale;
    if (skill) factor *= std::max(0.f, input.damage) / 100.;
    int hits = skill ? std::clamp(input.hits, 1, 999) : 1;
    auto d = estimate(atk, interval, enemy, type, skill ? input.power / 100. : 1., hits, factor);
    return {atk, aspd, interval, factor, d.per_hit, d.per_hit * hits, d.dps};
}

inline double cycle(const Output& normal, const Output& skill, double on, double off) {
    return on + off > 0 ? (skill.dps * on + normal.dps * off) / (on + off) : 0;
}
} // namespace ark::is_stats
