#include "../plugins/is_stats/model.h"
#include "../plugins/is_stats/damage.h"
#include "../plugins/damage_meter/event_history.h"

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

void test_damage() {
    DamageLog log;
    ArkEventV1 e;
    e.battle = 1;
    e.kind = ARK_BATTLE_START;
    e.sequence = 1;
    log.consume(e);
    std::snprintf(e.actor_id, sizeof(e.actor_id), "test");
    e.game_time = 2;
    e.actual_damage = -200;
    e.calculated_damage = -250;
    e.damage_type = ARK_DAMAGE_PHYSICAL;
    e.kind = ARK_DAMAGE;
    log.consume((++e.sequence, e));
    log.consume(e);
    log.begin_segment();
    for (auto t : {ARK_DAMAGE_MAGICAL, ARK_DAMAGE_TRUE, ARK_DAMAGE_ELEMENTAL, ARK_DAMAGE_HEAL}) {
        e.game_time += 2;
        e.damage_type = t;
        log.consume((++e.sequence, e));
    }
    e.kind = ARK_ELEMENTAL;
    log.consume((++e.sequence, e));
    e.kind = ARK_BATTLE_END;
    e.game_time = 12;
    log.consume((++e.sequence, e));
    const auto& info = log.details.at("test");
    CHECK(log.stats.total(true) == 800);
    CHECK(log.stats.total(false) == 1000);
    CHECK(log.stats.rows.at("test").elemental_buildup == 250);
    CHECK(log.stats.rows.at("test").types[3].actual == 200);
    CHECK(log.stats.ended && log.stats.duration() == 12);
    CHECK(!log.measuring && log.segment.duration() == 10 && log.segment.total(true) == 600);
    CHECK(info.maximum[0] == 200 && info.counts[0] == 1);
    CHECK(info.last_dps(12, 12, 5) == 40);
    CHECK(info.last_dps(12, 12, 10) == 60);
    CHECK(info.last_dps(12, 0, 10) == 0);
    e.battle++;
    e.game_time = 30;
    e.kind = ARK_BATTLE_START;
    e.partial = 1;
    log.consume((++e.sequence, e));
    CHECK(log.stats.partial && log.stats.duration() == 0 && log.details.empty() && !log.marked);
    e.game_time = 32;
    e.kind = ARK_DAMAGE;
    e.damage_type = ARK_DAMAGE_PHYSICAL;
    log.consume((++e.sequence, e));
    CHECK(log.details.at("test").last_dps(32, 2, 10) == 100);
    e.sequence += 20;
    e.game_time = 36;
    log.consume(e);
    CHECK(log.stats.partial && log.stats.duration() == 0 && log.stats.total(true) == 200);
    e.kind = ARK_DAMAGE;
    e.actual_damage = std::numeric_limits<double>::infinity();
    log.consume((++e.sequence, e));
    CHECK(log.stats.total(true) == 200);
}

void test_truncated_history() {
    ark::damage_meter::EventHistory events(2);
    ArkEventV1 e;
    e.kind = ARK_BATTLE_START;
    events.publish(e);
    e.kind = ARK_DAMAGE;
    e.damage_type = ARK_DAMAGE_PHYSICAL;
    e.actual_damage = e.calculated_damage = 50;
    e.actor_id[0] = 'A';
    for (int i = 0; i < 5; ++i) {
        e.game_time = i;
        events.publish(e);
    }
    ArkReadStatusV1 status;
    ArkEventV1 batch[2];
    DamageLog log;
    for (size_t i = 0, n = events.read(0, batch, 2, &status); i < n; ++i) log.consume(batch[i]);
    CHECK(log.stats.partial && log.stats.duration() == 1 && log.stats.total(true) == 100);
    CHECK(events.read(log.stats.sequence, batch, 2, &status) == 0);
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

int wmain() {
    try {
        test_filters();
        test_damage();
        test_truncated_history();
        test_estimate();
        std::printf("IS Stats: %d checks passed\n", checks);
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "IS Stats failed: %s\n", ex.what());
        return 1;
    }
}
