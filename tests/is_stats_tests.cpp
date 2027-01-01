#include "../plugins/is_stats/model.h"
#include "../plugins/is_stats/damage.h"
#include <cstdio>
#include <stdexcept>

using namespace ark::is_stats;

namespace {
int checks = 0;
void check(bool condition, const char* expr, int line) {
    ++checks;
    if (!condition) throw std::runtime_error("line " + std::to_string(line) + ": " + expr);
}
#define CHECK(x) check((x), #x, __LINE__)

bool near(double a, double b) { return std::abs(a - b) < .0001; }

void test_filters() {
    Run run;
    run.gold = 34;
    Source source;
    source.layer = 2;
    source.effects = {
        {"char_attribute_mul", {{"atk", .15}}, {{"selector.buildable", "ranged"}}},
        {"char_attribute_mul", {{"def", .25}}},
        {"char_attribute_add", {{"attack_speed", 9}}, {{"selector.profession", "MEDIC|SNIPER"}}},
        {"layer_char_attribute_add", {{"attack_speed", 7}, {"stack_by_res_cnt", 5}},
                                      {{"stack_by_res", "rogue_5_gold"}}},
        {"layer_char_attribute_mul", {{"atk", .1}, {"max_hp", .2}}},
        {"char_attribute_final_scaler", {{"respawn_time", -.35}}},
        {"char_attribute_add", {{"atk", 100}, {"prob", .1}}},
        {"char_attribute_mul", {{"atk", 100}}, {{"selector.sub_profession", "fastshot"}}},
        {"char_attribute_mul", {{"atk", 100}}, {}, {}, true},
        {"global_buff_normal", {{"atk", .6}, {"duration", 1}}, {{"key", "atk_up_on_skill_start"}}},
        {"level_char_limit_add", {{"value", 1}}},
        {"global_buff_stack_base_one", {{"damage_scale", 1.35}}, {{"key", "enemy_damage_scale[phy]"}}},
        {"global_buff_stack_base_one", {{"damage_scale", 1.1}}, {{"key", "enemy_damage_scale[phy]"}}},
        {"global_buff_normal", {{"max_hp", -.15}}, {{"key", "enemy_max_hp_down"}}},
        {"global_buff_stack", {{"sp_recovery_per_sec", .2}}, {{"key", "modify_sp_recover[normal]"}}},
        {"level_init_cost_add_by_layer", {{"value", 1}, {"stack_by_res_cnt", 3}},
                                         {{"stack_by_res", "rogue_5_gold"}}},
    };
    run.sources.push_back(source);
    auto report = calculate(run, {"sniper", "ranged"});
    auto& a = report.attributes;
    CHECK(near(a.at("atk").apply(100), 135));
    CHECK(near(a.at("def").apply(100), 125));
    CHECK(near(a.at("max_hp").apply(100), 140));
    CHECK(near(a.at("attack_speed").flat, 51));
    CHECK(near(a.at("respawn_time").scale, .65));
    CHECK(near(a.at("enemy_damage_scale[phy]").scale, 1.45));
    CHECK(near(a.at("enemy_max_hp_down").percent, -.15));
    CHECK(near(a.at("level_char_limit_add").flat, 1));
    CHECK(near(a.at("level_init_cost_add").flat, 11));
    CHECK(near(a.at("modify_sp_recover[normal]").flat, .2));
    CHECK(report.states[0][9] == State::timed && report.opening.size() == 1);
    CHECK(report.states.at(0).at(8) == State::inactive);
    CHECK(near(calculate(run, {"sniper", "ranged", "fastshot"}).attributes.at("atk").percent, 100.35));
    CHECK(calculate(run, {"sniper", "ranged", "other"}).states[0][7] == State::mismatch);
    report = calculate(run, {"warrior", "melee"});
    CHECK(near(report.attributes.at("atk").percent, .2));
    CHECK(near(report.attributes.at("attack_speed").flat, 42));
    CHECK(report.states[0][0] == State::mismatch);
    CHECK(calculate(run, {}).states[0][2] == State::mismatch);
    run.gold.reset();
    CHECK(calculate(run, {}).states[0][3] == State::conditional);
    run.sources[0].effects[3].active_layer = 3;
    CHECK(near(calculate(run, {}).attributes.at("attack_speed").flat, 21));
    run.sources[0].effects[3].active_layer = 0;
    CHECK(!calculate(run, {}).attributes.contains("attack_speed"));
    CHECK(near(Modifier{10, .5, 2}.apply(90), 300));
}

void test_theory() {
    Run run;
    run.sources.push_back({"id", "name", "", 1,
        {{"char_attribute_mul", {{"atk", .15}}},
         {"char_attribute_add", {{"attack_speed", 25}}},
         {"global_buff_stack_base_one", {{"damage_scale", 1.20}}, {{"key", "enemy_damage_scale[phy]"}}},
         {"global_buff_normal", {{"max_hp", -.15}}, {{"key", "enemy_max_hp_down"}}}}});
    auto report = calculate(run, {});
    Enemy target;
    target.def = 200;
    target.mr = 20;
    target.max_hp = 19000;
    target.rank = 1;
    Scenario s;
    s.atk = 1000; s.skill_atk = 50; s.skill_speed = 75;
    s.hits = 5; s.power = 110;
    auto basic = solve(s, target, report, false);
    auto result = solve(s, target, report, true);
    CHECK(near(basic.atk, 1150) && near(basic.dps, 1425));
    CHECK(near(result.atk, 1725));
    CHECK(near(result.per_hit, 2037));
    CHECK(near(result.interval, .5));
    CHECK(near(result.volley, 10185));
    CHECK(near(result.dps, 20370));
    CHECK(near(window(s, target, report).cycle_dps, 7740));
    CHECK(window(s, target, report).count == 30);
    s.apply_stats = false;
    CHECK(near(solve(s, target, report, false).atk, 1000));
    CHECK(near(solve(s, target, report, false).interval, 1));
    s.apply_damage = false;
    CHECK(near(solve(s, target, report, false).dps, 800));
    s.type = 1;
    CHECK(near(solve(s, target, report, false).dps, 800));
    s.skill_time = -1;
    CHECK(solve(s, target, report, true).dps == 0);
    auto estimated = preview(target, Stage{"rogue_5"}, 8, report);
    CHECK(near(estimated.hp, 19000 * 1.4 * 1.2 * .85));
    CHECK(near(estimated.def, 240));
    CHECK(near(solve(s, estimated, report, false).dps, 720));
    s.type = 2;
    CHECK(near(solve(s, estimated, report, false).dps, 1000));
    target.rank = 0;
    CHECK(near(preview(target, Stage{"rogue_5"}, 8, {}).hp, 26600));
    CHECK(near(preview(target, Stage{"rogue_6"}, 4, {}).hp, 19000));
    CHECK(near(preview(target, Stage{"rogue_6"}, 5, {}).hp, 24700));
    CHECK(std::string(reason({"char_random_target_attribute"})).find("随机") != std::string::npos);
    CHECK(std::string(reason({"global_buff_normal", {}, {{"key", "atk_up_on_skill_start"}}})).find("技能") != std::string::npos);
    CHECK(classify({"char_ability_new"}) == Group::mechanism);
}

void test_scenarios() {
    Stage sky{"rogue_5", "ro5_sv_1"}, later{"rogue_5","ro5_sv_1_dlc1"};
    Stage camp{"rogue_6", "ro6_t_8_b"}, hunt{"rogue_6","ro6_c_1"};
    CHECK(sky.kind() == Kind::sky && later.kind() == Kind::sky);
    CHECK(hunt.kind() == Kind::hunt && camp.kind() == Kind::resident);
    CHECK(effective_floor(later, 4) == 6 && effective_floor(sky, 6) == 5);
    Enemy e;
    e.max_hp = 10000;
    CHECK(near(preview(e, sky, 6, {}, 1, 2).max_hp, 10000 * .5 * 1.4 * 1.03 * 1.03));
    CHECK(near(preview(e, sky, 7, {}, 1, 1).max_hp, 14560));
    CHECK(near(preview(e, camp, 16, {}, 1, 3).max_hp, 13000 * std::pow(1.25, 3)));
    e.rank = 2;
    auto boss = preview(e, sky, 14, {});
    CHECK(near(boss.all_incoming * boss.incoming, .8));
    e.rank = 0; e.id = "enemy_2101_dyspll";
    CHECK(near(preview(e, sky, 7, {}).max_hp, 15000));
    e.id.clear();
    Run run;
    run.sources.push_back({"a", "mixed", "", 1, {
        {"immediate_reward"}, {"char_attribute_add", {{"attack_speed", 5}}},
        {"global_buff_normal", {{"max_hp", .6}}, {{"key", "rogue_6_enemy_hp_savage"}}}
    }});
    CHECK(belongs(run.sources[0], Group::explore) && belongs(run.sources[0], Group::combat));
    CHECK(belongs(run.sources[0], Group::speed) && belongs(run.sources[0], Group::enemy));
    CHECK(near(preview(e, camp, 4, calculate(run, {})).hp, 6000));
    CHECK(near(preview(e, hunt, 4, calculate(run, {})).hp, 10000));
    run.sources = {{"s", "", "", 1, {
        {"global_buff_normal", {{"atk", .6},{"duration",1}}, {{"key","atk_up_on_skill_start"}}},
        {"global_buff_normal", {{"atk", .05},{"max_stack_cnt",40}}, {{"key","atk_up_on_skill_start[stacked]"}}},
        {"global_buff_normal", {{"damage_scale",3}}, {{"key","rogue_6_char_first_damage"}}},
        {"global_buff_normal", {{"atk",.08}}, {{"key","rogue_6_relic_inventory"}}}
    }}};
    Scenario t;
    t.atk = 100; t.hits = 2; t.first_frame = 0; t.duration = 2;
    auto rep = calculate(run, {});
    CHECK(near(window(t, {}, rep).total, 165 * 4 + 105 * 2));
    CHECK(near(solve(t, {}, rep, false).atk, 100));
    Conditions env; env.uses = 60; env.fresh_enemy = false; env.scrap = 3;
    auto result = window(t, {}, calculate(run, {}, env));
    CHECK(result.count == 2 && near(result.total, 384*2 + 324*2));
    t.first_frame = 60;
    CHECK(window(t, {}, rep).count == 0);
    t.automatic = true;
    BonusReport sp;
    sp.attributes["char_skill_cost_mul"].scale = .5;
    sp.attributes["modify_sp[born]"].flat = 3;
    sp.attributes["modify_sp_recover[normal]"].flat = .2;
    CHECK(near(window(t, {}, sp).off, 12.5) && near(window(t, {}, sp).delay, 10));
}

void test_catalog() {
    std::istringstream in(
        "IS_STATS_V2\nT\t0\t0\nT\t10070\t50\n"
        "O\ttest\tTest\tsniper\tranged\tfastshot\t2\t90\t437\t540\t1\t100\t90\t0\n"
        "K\ttest\t3\tBurst\t10\t0\t1.1\t5\t-0.11\t15\t30\n"
        "S\trogue_5\tid\tNode\tnormal\t0\t0\t0\n"
        "E\tx\tA\t0\t1\t19000\t200\t20\t2\n"
        "S\trogue_5\tid\tNode\treplacement\t1\t0\t0\n"
        "E\ty\tB\t0\t0\t1700\t0\t0\t1\nEND\t2\t2\n");
    auto c = Catalog::parse(in);
    Run run;
    run.topic = "rogue_5"; run.focus = "id";
    CHECK(c.match(run) == 0);
    run.focus = "";
    CHECK(c.match(run) == -1);
    run.focus = "id"; run.topic = "rogue_3";
    CHECK(c.match(run) == -1);
    CHECK(c.stages[0].rows[0].max_hp == 19000 && c.stages[1].rows[0].spawn == 1);
    CHECK(c.favor(0) == 0 && c.favor(10070) == 50 && c.favor(25570) == 50);
    auto& op = c.ops.at("test");
    CHECK(near(op.phases.at(2).attack(90, 50), 630));
    CHECK(near(op.phases.at(2).attack(1, 0), 437));
    Scenario s;
    s.atk = 630;
    s.preset(op.skills.at(0));
    CHECK(s.hits == 5 && s.cooldown == 30);
    CHECK(near(solve(s, c.stages[0].rows[0], {}, true).dps, (693-200)*5/.9));
    for (std::string bad : {"test", "IS_STATS_V2\n", "IS_STATS_V2\nT\t0\tNaN\nEND\t0\t1\n",
                            "IS_STATS_V2\nS\ta\tb\tc\td\t5\t1\t1\nEND\t1\t1\n"}) {
        std::istringstream stream(bad);
        bool rejected = false;
        try { Catalog::parse(stream); } catch (const std::exception&) { rejected = true; }
        CHECK(rejected);
    }
}

void test_depth_and_switches() {
    Run run;
    locate(run, "zone_sky_1", "focus");
    locate(run, "zone_portal_normal_2_1", "map");
    CHECK(!run.floor);
    locate(run, "zone_4_1", "trace");
    locate(run, "zone_3", "previous");
    CHECK(run.floor == 4 && run.floor_source == "trace");
    CHECK(map_floor("zone_6_b") == 6 && map_floor("zone_42") == 0);
    CHECK(stage_floor({"rogue_5","ro5_e_5_13"}) == 5);
    CHECK(stage_floor({"rogue_5","ro5_sv_2_b"}) == 0);
    CHECK(stage_floor({"rogue_5","ro5_sv_2_b_dlc1"}) == 6);
    CHECK(stage_floor({"rogue_6","ro6_t_8_b"}) == 0);
    CHECK(stage_floor({"rogue_6","ro6_b_4"}) == 0);

    run.sources = {
        {"a","", "", 1, {{"char_attribute_mul",{{"atk",.2}}},
            {"global_buff_normal",{{"atk",.5}},{{"key","rogue_2_attr_up[evade]"}}}}},
        {"b","", "", 1, {{"global_buff_normal",{{"atk",.8}},{{"key","rogue_2_attr_up[evade]"}}}}},
        {"c","", "", 1, {{"global_buff_normal",{{"attack_speed",50}},{{"key","rogue_5_attr_up[evade]"},
            {"selector.profession","TANK"}}}}},
        {"d","", "", 1, {{"global_buff_normal",{{"damage_scale",1.3}},{{"key","enemy_weak[levitateAndMassLoss]"}}},
            {"global_buff_stack_base_one",{{"damage_scale",1.35}},{{"key","enemy_damage_scale[phy]"}}}}},
        {"e","", "", 1, {{"char_attribute_add",{{"attack_speed",54}}}}},
        {"f","", "", 1, {{"global_buff_normal",{{"atk",.05},{"max_stack_cnt",40}},{{"key","atk_up_on_skill_start[stacked]"}}}}}
    };
    Role sniper{"sniper","ranged"};
    auto rep = calculate(run, sniper);
    CHECK(rep.switches.size() == 4 && !rep.switches.contains("c"));
    CHECK(!rep.switches.at("a").on && rep.switches.at("f").on);
    CHECK(near(rep.get("atk").percent, .2) && near(rep.get("field.atk").percent, 0));
    CHECK(near(rep.vulnerability(0), 1.35) && near(rep.vulnerability(1), 1));
    Conditions env;
    env.enabled = {{"a",true},{"b",false},{"d",true},{"f",false}};
    rep = calculate(run, sniper, env);
    CHECK(near(rep.get("atk").percent, .2) && near(rep.get("field.atk").percent, .5));
    CHECK(near(rep.stacked_atk, 0) && near(rep.vulnerability(0), 1.35 * 1.3));
    CHECK(near(rep.vulnerability(1), 1.3));
    Scenario sc;
    sc.atk = 100; sc.haste = 8;
    CHECK(near(speed_ratio(sc, rep), 1.5));
    CHECK(near(solve(sc, {}, rep, true).per_hit, 100 * 1.2 * 1.5 * 1.35 * 1.3));
    env.enabled["b"] = true;
    env.enabled["f"] = true; env.stacks["f"] = 45;
    rep = calculate(run, sniper, env);
    CHECK(near(rep.get("field.atk").percent, 1.3) && near(rep.stacked_atk,2));
}

void test_chen(const Catalog& c) {
    const auto& p = c.ops.at("char_1013_chen2");
    Operator op;
    op.level = 90; op.phase = 2; op.potential = 1;
    op.trust = 50; op.skill_index = 2; op.skill_rank = 9;
    op.ranks = {7,8,10}; op.skills_read = true;
    Training t(c,p,&op);
    CHECK(t.base.atk == 853 && t.ammo && near(t.base.spare_shot, .20));
    auto rows = compare_skills(p,t,{});
    CHECK(rows.size() == 4 && rows[1].rank == 7 && rows[2].rank == 9 && rows[3].rank == 10);
    CHECK(near(rows[1].hit, 853 * 1.7 * 1.5));
    CHECK(near(rows[1].interval, 64./30) && near(rows[1].dps, rows[1].hit * 30 / 64));
    CHECK(rows[1].ammo == 4 && near(rows[1].total, rows[1].volley * 5));
    CHECK(rows[2].ammo == 8 && rows[2].charged == 20);
    CHECK(rows[3].hits == 2 && near(rows[3].hit, 2559) && near(rows[3].volley, 5118));
    CHECK(near(rows[3].dps, 5118 * 30. / 64) && near(rows[3].total, 5118 * 20));
    op.skill_rank = 10; op.ranks = {10,10,10};
    rows = compare_skills(p,Training(c,p,&op),{});
    CHECK(near(rows[2].hit, 2303.1) && near(rows[2].dps, 2303.1 * 30 / 64));
    CHECK(near(rows[1].dps, 2559 * 30. / 64));
    std::printf("Chen E2 90 M3 / 0 DEF: S1 %.2f %.2f, S2 %.2f %.2f, S3 %.2f x2 %.2f\n",
                rows[1].hit, rows[1].dps, rows[2].hit, rows[2].dps, rows[3].hit, rows[3].dps);
    op.module = "uniequip_002_chen2"; op.module_level = 3;
    auto x = Training(c,p,&op);
    CHECK(near(x.base.spare_shot, .25) && near(compare_skills(p,x,{})[1].hit, 913 * 2 * 1.6));
    op.module = "uniequip_003_chen2";
    auto y = Training(c,p,&op);
    rows = compare_skills(p,y,{});
    CHECK(near(rows[0].hit, 953 * 1.15 * 1.5));
    CHECK(near(rows[1].hit, 953 * 2.28 * 1.5) && near(rows[1].interval, 58./30));
    op.phase = 1; op.level = 80; op.ranks = {7,7,0}; op.skill_rank = 7;
    auto e1 = Training(c,p,&op);
    CHECK(!e1.module && compare_skills(p,e1,{}).size() == 3);
    op.ranks = {}; op.skills_read = false;
    rows = compare_skills(p,Training(c,p,&op),{});
    CHECK(rows.size() == 2 && rows[1].slot == 2 && rows[1].rank == 7);
    op.skill_rank = 0; op.ranks = {4,0,0}; op.phase = 0;
    CHECK(compare_skills(p,Training(c,p,&op),{}).size() == 2);
    BonusReport magazine;
    magazine.ammo_atk = .02; magazine.ammo_limit = .6;
    magazine.ammo_seconds = 15; magazine.ammo_speed = 100;
    auto buffed = compare_skills(p,t,magazine);
    CHECK(buffed[1].interval < 2 && buffed[1].dps > rows[1].dps);
    CHECK(buffed[3].volley > buffed[3].hit * 2);
    CHECK(buffed[2].charged_dps > 0 && !near(buffed[2].charged_dps, buffed[2].dps));
    Run run;
    run.sources.push_back({"ammo","", "", 1, {
        {"global_buff_normal",{{"attack_speed",100},{"duration",15}},{{"key","ammo_skill_start_attri_up"}}},
        {"global_buff_normal",{{"attack_speed",10}},{{"key","enemy_attack_speed_down"},{"selector.enemy_level_type","ELITE"}}},
        {"global_buff_normal",{{"damage_resistance",.2}},{{"key","enemy_damage_resistance[inf]"}}},
        {"global_buff_normal",{{"max_hp",1.25}},{{"key","enemy_max_hp_down"},{"selector.enemy_level_type","BOSS"}}}}});
    auto r = calculate(run, p.role);
    CHECK(r.ammo_speed == 100 && r.switches.at("ammo").on);
    CHECK(near(r.enemy_stat(1,"attack_speed").apply(100), 110));
    Enemy boss;
    boss.max_hp = 800; boss.rank = 2;
    CHECK(near(preview(boss,{},0,r).hp,1000));
    boss.rank = 1;
    CHECK(near(preview(boss,{},0,r).hp,800));
    Conditions options;
    options.enabled["ammo"] = false;
    r = calculate(run, p.role, options);
    CHECK(r.ammo_speed == 0 && near(compare_skills(p,t,r)[1].hit, 853 * 1.7 * 1.5 * .8));
    options.ammo_skills = false;
    CHECK(calculate(run, p.role, options).switches.empty());
}

void verify_damage(const Catalog& c) {
    const auto& chen = c.ops.at("char_1050_chen3");
    Training t(c, chen, nullptr);
    auto fire = compare_skills(chen, t, {});
    CHECK(fire.size() == 4 && t.base.atk == 770 && fire[1].hits == 2);
    const auto& s2 = fire[2];
    CHECK(s2.parts.size() == 2 && s2.stats.size() == 2);
    CHECK(s2.parts[0].count == 10 && near(s2.parts[0].total, 41764.8));
    CHECK(s2.parts[1].count == 5 && near(s2.parts[1].hit, 3180.1));
    CHECK(near(s2.total, 57665.3) && near(s2.dps, 57665.3 * 30. / 307));
    CHECK(near(s2.stats[1].atk, 3180.1) && s2.stats[1].hp == 2910 && s2.stats[1].def == 425);
    CHECK(fire[3].parts.size() == 2 && near(fire[3].parts[0].hit, 770 * 1.13 * 5.8));
    Enemy high;
    high.hp = 200000;
    CHECK(near(compare_skills(chen,t,{},high)[3].hit, 12000));
    BonusReport haste;
    haste.attributes["attack_speed"].flat = 100;
    auto fast = compare_skills(chen,t,haste)[2];
    CHECK(fast.parts[1].count > 5 && near(fast.parts[0].total, s2.parts[0].total));
    BonusReport once;
    once.first_damage = 2;
    once.opening.push_back({.25, 1});
    auto first = compare_skills(chen,t,once)[2];
    CHECK(near(first.parts[1].total, s2.parts[1].total));
    CHECK(near(first.total, s2.total + s2.hit + 3 * .25 * 770 * 4.8));
    Operator op;
    op.id = "char_4195_radian";
    op.level = 90; op.phase = 2; op.potential = 1; op.trust = 50;
    op.ranks = {10,10,10}; op.skill_index = 3;
    CHECK(!op.set_module("uniequip_003_ling", 3, "出战"));
    CHECK(!op.set_module("uniequip_001_radian", 3, "出战"));
    CHECK(!op.set_module("uniequip_003_radian", 0, "出战") && !op.module_read);
    CHECK(op.set_module("uniequip_003_radian", 3, "出战"));
    const auto& arc = c.ops.at(op.id);
    Training b(c, arc, &op);
    CHECK(b.module && b.module->code == "SO-B" && b.base.atk == 551);
    auto rows = compare_skills(arc,b,{});
    CHECK(rows[0].stats.size() == 2 && near(rows[0].stats[1].atk,807.12));
    CHECK(rows[3].parts.size() == 2 && near(rows[3].stats[1].atk,1918.62));
    CHECK(near(rows[3].parts[1].hit, 1918.62 * 1.35));
    CHECK(rows[3].stats[1].label.find("×3") != std::string::npos);
    CHECK(rows[3].total > rows[3].parts.front().total);
    BonusReport on_cast;
    on_cast.opening.push_back({.5, 5});
    on_cast.stacked_atk = .1;
    auto activated = compare_skills(arc,b,on_cast);
    CHECK(near(activated[0].total, rows[0].total));
    CHECK(activated[3].parts[0].total > rows[3].parts[0].total);
    CHECK(near(activated[3].parts[1].total, rows[3].parts[1].total));
    CHECK(near(rows[1].stats[0].def, 163 * 1.8));
    Run run;
    run.topic = "rogue_5";
    Conditions opts;
    opts.radian_stacks = 4;
    auto stacked = compare_skills(arc,b,{}, {}, &run, opts);
    CHECK(near(stacked[3].parts[0].total, rows[3].parts[0].total * 2.2));
    CHECK(near(stacked[3].parts[1].total, rows[3].parts[1].total));
    run.topic = "rogue_6";
    CHECK(near(compare_skills(arc,b,{},{},&run,opts)[3].total, rows[3].total));
    CHECK(op.set_module("uniequip_002_radian", 3, "本局队伍"));
    Training a(c, arc, &op);
    CHECK(a.module && a.module->code == "SO-A" && a.base.atk == 529);
    auto s = compare_skills(arc,a,{})[2];
    CHECK(near(s.parts[1].hit, 1454.88) && s.parts[1].count == 14 * 3 * 3);
    op.level = 45;
    CHECK(!Training(c, arc, &op).module);
    CHECK(op.set_module("uniequip_002_radian", 3, "场上干员"));
    CHECK(Training(c, arc, &op).module);
    int summoners = 0, slots = 0;
    for (auto& [id, profile] : c.ops) {
        if (profile.role.branch != "summoner") continue;
        ++summoners;
        Training train(c, profile, nullptr);
        for (auto& line : compare_skills(profile, train, {})) {
            if (line.slot) ++slots;
            CHECK(line.parts.size() >= 2 && !line.missing && line.stats.size() >= 2);
            double total = 0;
            for (auto& part : line.parts) total += part.total;
            CHECK(total > 0 && near(line.total, total) && near(line.total, line.seconds * line.dps));
        }
    }
    CHECK(summoners >= 7 && slots >= 17);
    const auto& ling = c.ops.at("char_2023_ling");
    op.id = ling.role.id; op.level = 90;
    CHECK(op.set_module("uniequip_002_ling", 3, "出战"));
    auto dragon = compare_skills(ling, Training(c, ling, &op), {})[3];
    CHECK(dragon.parts.size() == 4 && dragon.parts.back().count == 240);
    CHECK(dragon.stats[2].label.find("×3") != std::string::npos);
    // ArkStudio, E2 L90 P1 SUM-Y3. Higher form, before and during S3.
    const auto off = compare_skills(ling, Training(c,ling,&op), {})[0].stats.at(2);
    CHECK(near(off.hp,7714) && near(off.atk,1589.4) && near(off.def,761.4));
    CHECK(near(off.mr,20) && near(off.interval,2.3));
    CHECK(near(dragon.stats[2].atk,2472.4) && near(dragon.stats[2].def,1184.4));
    const auto& mag = c.ops.at("char_248_mgllan");
    auto drone = compare_skills(mag, Training(c,mag,nullptr), {})[1];
    CHECK(drone.parts[1].count == 0 && near(drone.parts[1].total,0));
    std::printf("IS Stats: Chen S2 %.2f + %.2f = %.2f, %.2f DPS, %d summoners / %d skills\n",
        s2.parts[0].total, s2.parts[1].total, s2.total, s2.dps, summoners, slots);
}

void verify_local(const wchar_t* path) {
    Catalog c;
    c.load(std::filesystem::path(path));
    CHECK(c.error.empty());
    test_chen(c);
    verify_damage(c);
    Run spike; spike.topic = "rogue_4"; spike.focus = "ro4_n_4_10";
    auto& encounter = c.stages.at(c.match(spike));
    spike.sources.push_back(inspiration("rogue_4_fragment_F_25"));
    bool verified_spike = false;
    for (const auto& unit : encounter.rows) {
        auto base = preview(unit, encounter, 1, {}, 1, 4);
        auto buffed = preview(unit, encounter, 1, calculate(spike,{}), 1, 4);
        if (unit.id == "enemy_2073_skzrck") {
            CHECK(near(base.hp, 42500) && near(buffed.hp,21250));
            verified_spike = true;
        } else CHECK(near(base.hp, buffed.hp));
    }
    CHECK(verified_spike);
    size_t ranks = 0, slots = 0;
    for (const auto& [id, profile] : c.ops) {
        Training sample(c,profile,nullptr);
        for (auto& ref : profile.references) {
            auto row = skill_line(profile, sample, ref, {}, {});
            CHECK(std::isfinite(row.hit) && std::isfinite(row.dps) && row.dps >= 0 && row.hit >= 0);
            ++ranks;
        }
        auto all = compare_skills(profile,sample,{});
        for (auto& line : all) {
            if (!line.slot) continue;
            ++slots;
            CHECK(!line.missing && line.slot <= 3 && line.rank > 0);
        }
    }
    std::printf("IS Stats: %zu skill levels, %zu slots checked\n", ranks, slots);
    Run run;
    run.topic = "rogue_5";
    auto hp = [&](const char* id, const char* key) {
        run.focus = id;
        CHECK(c.match(run) >= 0);
        for (const auto& e : c.stages.at(c.match(run)).rows)
            if (e.id == key) return e.hp;
        return -1.;
    };
    CHECK(near(hp("ro5_n_1_1","enemy_1395_dhxts"), 1700));
    CHECK(near(hp("ro5_n_1_1","enemy_1396_dhdts"), 19000));
    CHECK(near(hp("ro5_e_1_1","enemy_1395_dhxts"), 2040));
    CHECK(near(hp("ro5_e_1_1","enemy_1396_dhdts"), 22800));
    CHECK(c.ops.at("char_103_angel").phases.at(2).attack(90, 50) == 630);
    CHECK(near(hp("ro5_sv_1","enemy_10078_mprein_2"), 16000));
    run.topic = "rogue_6";
    CHECK(near(hp("ro6_t_8","enemy_10077_mpbarr"), 6000));
    int sky = 0, resident = 0;
    for (auto& stage : c.stages) {
        if (stage.kind() == Kind::sky) ++sky;
        if (stage.kind() == Kind::resident) ++resident;
    }
    CHECK(sky >= 42 && resident == 8);
    auto standard = [&](const char* id, const char* module, int slot) {
        const auto& p = c.ops.at(id);
        Scenario t;
        for (auto& m : p.modules) if (m.id == module && m.level == 3)
            t.training(p, 2, 90, 50, 1, &m);
        for (auto& skill : p.skills)
            if (skill.rank == 10 && skill.index == slot) t.preset(skill);
        return t;
    };
    auto a = standard("char_103_angel", "uniequip_003_angel", 3);
    auto w = window(a, {}, {});
    CHECK(a.atk == 673 && a.hits == 5);
    CHECK(solve(a, {}, {}, true).frames == 20);
    CHECK(w.count == 23 && near(w.total, 90242.57) && std::round(w.dps) == 6016);
    CHECK(near(w.off, 30) && near(w.delay, 10));
    auto b = standard("char_103_angel", "uniequip_003_angel", 2);
    CHECK(window(b, {}, {}).count == 18 && near(window(b, {}, {}).dps, 4280.28));
    auto v = standard("char_172_svrash", "uniequip_002_svrash", 3);
    CHECK(near(window(v, {}, {}).total, 68493.425));
    CHECK(near(solve(v, {}, {}, true).extra, 270.725));
    CHECK(c.ops.at("char_103_angel").bonus(4, nullptr).atk == 27);
    CHECK(c.ops.at("char_103_angel").references.size() == 30);
    const auto& ref = c.ops.at("char_103_angel").references.back();
    CHECK(ref.skill.rank == 10 && ref.description.find("110%") != std::string::npos);
    auto regular = [&](const char* id) {
        Scenario s;
        s.training(c.ops.at(id), 2, 90, 50, 1, nullptr);
        return s;
    };
    CHECK(regular("char_010_chen").basic_hits == 2);
    CHECK(regular("char_350_surtr").talent_mr == 20);
    CHECK(solve(regular("char_172_svrash"), {}, {}, false).dps > 0);
    std::printf("IS Stats: %zu profiles and %zu stages\n", c.ops.size(), c.stages.size());
}

void test_outside() {
    Run run;
    run.topic = "rogue_4";
    const Role role{"warrior", "melee"};
    Outside item{"rogue_4_fragment_F_14", "灵感", "兴亡"};
    CHECK(!add_forecast(run,item,inspiration(item.id)));
    item.selected = true;
    CHECK(add_forecast(run,item,inspiration(item.id)));
    CHECK(!add_forecast(run,item,inspiration(item.id)));
    CHECK(near(calculate(run,role).get("atk").apply(100),130));
    CHECK(near(calculate(run,role).get("max_hp").apply(100),150));
    run.sources.clear();
    item.id = "rogue_4_fragment_F_04";
    CHECK(add_forecast(run,item,inspiration(item.id)));
    Conditions on;
    on.enabled[item.id] = true;
    CHECK(calculate(run,role).get("field.attack_speed").flat == 0);
    CHECK(calculate(run,role,on).get("field.attack_speed").flat == 50);
    CHECK(calculate(run,{"sniper","ranged"},on).get("field.attack_speed").flat == 0);
    run.sources.clear();
    item.id = "rogue_4_fragment_F_25";
    CHECK(add_forecast(run,item,inspiration(item.id)));
    Enemy e; e.max_hp = 1000; e.name = "年代之刺";
    CHECK(near(calculate(run,role).spike_hp, .5));
    CHECK(near(preview(e, Stage{"rogue_4"}, 1, calculate(run,role)).hp, 425));
    CHECK(near(preview(e, Stage{"rogue_4"}, 2, calculate(run,role)).hp, 450));
    e.name = "其他敌人";
    CHECK(near(preview(e, Stage{"rogue_4"}, 1, calculate(run,role)).hp, 850));
    run.sources.clear();
    run.topic = "rogue_5";
    Outside coin{"rogue_5_copper_F_10_b","通宝","test"};
    coin.layer = 2;
    Source s{"rogue_5_copper_buff_F_10_a", "", "", 1,
        {{"layer_char_attribute_mul", {{"atk",.2}}, {{"trig_type","TAKE_OUT"}}},
         {"copper_unlock_layer", {{"max",3}}, {{"trig_type","TAKE_OUT"}}}}};
    CHECK(!add_forecast(run,coin,s));
    coin.selected = true;
    CHECK(add_forecast(run,coin,s));
    CHECK(near(calculate(run,role).get("atk").percent,.4));
    run.sources.clear();
    coin.layer = 6;
    CHECK(add_forecast(run,coin,s));
    CHECK(near(calculate(run,role).get("atk").percent,.6));
    run.in_battle = true;
    run.sources.clear();
    CHECK(!add_forecast(run,coin,s));
    s.effects[0].active_layer = 3;
    run.sources.push_back(s);
    CHECK(near(calculate(run,role).get("atk").percent,.6));
    run.sources[0].effects[0].inactive = true;
    CHECK(!calculate(run,role).get("atk").percent);
    run = {};
    run.topic = "rogue_3";
    Outside song{"node_effect_R_E1_a","密文板","歌唱"};
    song.selected = true;
    CHECK(add_forecast(run,song,{song.id,"","",1,{{"char_attribute_add",{{"attack_speed",50}}}}}));
    CHECK(calculate(run,role).get("attack_speed").flat == 50);
    run.focus = "ro3_n_1_1";
    CHECK(near(preview_bonuses(run,Stage{"rogue_3","ro3_n_1_1"}).get("attack_speed").flat,50));
    CHECK(near(preview_bonuses(run,Stage{"rogue_3","ro3_n_1_2"}).get("attack_speed").flat,0));
    Run sky;
    sky.topic = "rogue_5";
    Source curse{"rogue_5_copper_buff_B_02_a"};
    Effect eff{"global_buff_normal", {{"max_hp",1.1}}, {{"key","enemy_max_hp_down"},
           {"selector.enemy_level_type","ELITE"},{"trig_type","TAKE_OUT"}}};
    curse.effects.push_back(eff);
    eff.numbers["max_hp"] = 1.2;
    for (auto key : {"BATTLE","BATTLE_HARD"}) {
        eff.strings["validator.roguelike_sky_zone_event_type"] = key;
        curse.effects.push_back(eff);
    }
    sky.sources.push_back(curse);
    CHECK(near(preview_bonuses(sky,Stage{"rogue_5","ro5_n_1_1"}).enemy_stat(1,"max_hp").apply(1000),1100));
    CHECK(near(preview_bonuses(sky,Stage{"rogue_5","ro5_sv_1"}).enemy_stat(1,"max_hp").apply(1000),1300));
    CHECK(near(preview_bonuses(sky,Stage{"rogue_5","ro5_sv_1"}).enemy_stat(0,"max_hp").apply(1000),1000));
    CHECK(outside_kind(song.id) == "密文板" && outside_kind("rogue_6_feature_scrap_P_04") == "加工品");
}

void test_estimate() {
    Enemy e;
    e.def = 200;
    e.mr = 30;
    CHECK(near(estimate(1000, 2, e, 0, 1.1, 5, 1.2).dps, 2700));
    CHECK(near(estimate(1000, 1, e, 1, 1., 1, 1.).dps, 700));
    CHECK(near(estimate(1000, 1, e, 2, 1., 1, 1.).dps, 1000));
    CHECK(estimate(80, 1, e, 0, 1, 1, 1).per_hit == 4);
    CHECK(estimate(80, 0, e, 0, 1, 1, 1).dps == 0);
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        test_filters();
        test_scenarios();
        test_depth_and_switches();
        test_theory();
        test_catalog();
        if (argc == 2) verify_local(argv[1]);
        test_estimate();
        test_outside();
        std::printf("IS Stats: %d checks passed\n", checks);
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "IS Stats failed: %s\n", ex.what());
        return 1;
    }
}
