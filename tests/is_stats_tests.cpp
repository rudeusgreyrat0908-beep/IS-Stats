#include "../plugins/is_stats/model.h"
#include "../plugins/is_stats/theory.h"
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
    CHECK(report.pending == 3);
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
    CHECK(near(result.atk, 1650));
    CHECK(near(result.per_hit, 1938));
    CHECK(near(result.interval, .5));
    CHECK(near(result.volley, 9690));
    CHECK(near(result.dps, 19380));
    CHECK(near(cycle(basic, result, 15, 30), 7410));
    CHECK(cycle(basic, result, 0, 0) == 0);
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
    CHECK(std::string(reason({"unknown"})).find("暂未支持") != std::string::npos);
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
    CHECK(near(solve(s, c.stages[0].rows[0], {}, true).dps, (693-200)*5/.89));
    for (std::string bad : {"test", "IS_STATS_V2\n", "IS_STATS_V2\nT\t0\tNaN\nEND\t0\t1\n",
                            "IS_STATS_V2\nS\ta\tb\tc\td\t5\t1\t1\nEND\t1\t1\n"}) {
        std::istringstream stream(bad);
        bool rejected = false;
        try { Catalog::parse(stream); } catch (const std::exception&) { rejected = true; }
        CHECK(rejected);
    }
}

void verify_local(const wchar_t* path) {
    Catalog c;
    c.load(std::filesystem::path(path));
    CHECK(c.error.empty());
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
    std::printf("IS Stats: %zu profiles and %zu stages\n", c.ops.size(), c.stages.size());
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
        test_theory();
        test_catalog();
        if (argc == 2) verify_local(argv[1]);
        test_estimate();
        std::printf("IS Stats: %d checks passed\n", checks);
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "IS Stats failed: %s\n", ex.what());
        return 1;
    }
}
