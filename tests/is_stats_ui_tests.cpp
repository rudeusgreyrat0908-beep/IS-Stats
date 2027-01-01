// Exercises populated tabs without launching a client, a window, or a graphics device.
#include "../plugins/is_stats/panel.h"
#include <imgui.h>

#include <cstdio>

using namespace ark::is_stats;

int wmain(int argc, wchar_t** argv) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720);
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.Fonts->AddFontDefault();
    if (!io.Fonts->Build()) return 1;

    Panel panel;
    Snapshot view;
    view.run.topic = "rogue_5";
    view.run.focus = "ro5_n_1_1";
    view.run.grade = 8;
    view.run.started = 77;
    view.run.sources = {
        {"rogue_5_relic_legacy_24", "显圣吊坠", "", 1,
         {{"char_attribute_mul", {{"atk", .15}}, {{"selector.buildable", "ranged"}}}}},
        {"rogue_5_relic_legacy_20", "军团护心镜", "", 1, {{"char_attribute_mul", {{"def", .25}}}}},
        {"switch", "闪避加攻", "", 1, {{"global_buff_normal", {{"atk", 1.3}}, {{"key", "rogue_2_attr_up[evade]"}}}}},
        {"unknown", "conditional", "", 1, {{"custom_condition"}}}
    };
    view.run.outside.push_back({"rogue_5_copper_F_10_a","通宝","通宝示例","<color=#2fac78>加攻</color>",
                               "已投出",{"rogue_5_copper_buff_F_10_a"},true,2});
    add_forecast(view.run,view.run.outside.front(),{"rogue_5_copper_buff_F_10_a","","",1,
                 {{"layer_char_attribute_mul",{{"atk",.20}},{{"trig_type","TAKE_OUT"}}}}});
    Operator op{"char_103_angel", "能天使", {"sniper", "ranged"}, "skchr_angel_3", true};
    op.interval = 1.;
    op.raw = {1673, 621, 201, 0, 100};
    op.current = {1840.3, 658.26, 201, 0, 112};
    view.units[op.id] = op;
    view.deployed = {op, op};
    view.enemies = {{20, "enemy_1395_dhxts", "田鼷", 3, 4, 1700, 1700, 0, 0},
                    {21, "enemy_1395_dhxts", "田鼷", 3, 4, 915.25, 1700, 0, 0}};
    view.run.roster.emplace(op.id, op);
    panel.catalog.stages.push_back({"rogue_5","ro5_n_1_1","狡鼷三窟","level",0,false,false,view.enemies});
    panel.catalog.stages[0].rows[0].spawn = 2;
    auto& p = panel.catalog.ops[op.id];
    p.name = op.name;
    p.role = op.role;
    p.phases[2] = {90,437,540,1,100,90,0};
    p.skills.push_back({3,"过载模式",10,0,1.1,5,-.11,15,30});
    for (int page = 0; page < 7; ++page) {
        for (int tick = 0; tick < 3; ++tick) {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({10, 10});
            ImGui::SetNextWindowSize({810, 535});
            ImGui::Begin("test");
            switch (page) {
            case 0: panel.draw(view, true); break;
            case 1: panel.bonuses(view.run, &op); break;
            case 2: panel.damage(view, &op); break;
            case 3: panel.enemies(view); break;
            case 4: panel.nodes(view); break;
            case 6: panel.combat(view, &op); break;
            case 5: panel.row = 0; panel.damage(view, &op); break;
            }
            ImGui::End();
            ImGui::Render();
        }
        if (panel.selected != op.id || ImGui::GetDrawData()->TotalVtxCount < 100) return 2;
    }
    if (panel.stage != 0 || panel.floor != 1 || panel.floor_source.empty()) return 3;
    view.run.focus.clear();
    panel.sync(view);
    if (panel.stage != -1 || panel.row != -1) return 4;
    view.run.focus = "ro5_n_1_1";
    panel.sync(view);
    if (!panel.open_node || panel.stage != 0) return 5;
    panel.row = 0;
    view.battle = true;
    panel.sync(view);
    if (panel.row != -1 || panel.stage != -1) return 6;
    panel.target = 21;
    view.enemies.clear();
    panel.sync(view);
    if (panel.target) return 7;
    view.battle = false;
    view.run = {};
    panel.sync(view);
    panel.follow = false;
    panel.choose_stage(0);
    panel.grade = 4;
    panel.resolve_floor(view.run);
    if (std::abs(panel.projected(view.run, 0).hp - 2380. * 1.01) > .001) return 8;
    view.run.topic = "rogue_5";
    op.phase = 2; op.level = 90; op.potential = 4; op.trust = 50;
    op.ranks = {7,8,10}; op.skills_read = true;
    op.skill_index = 3; op.skill_rank = 10; op.module = "Y"; op.module_level = 3;
    p.potential[4] = {27,0}; p.modules.push_back({"Y","module",3,60,{43,0}});
    p.references.push_back({p.skills[0],1,"test"});
    view.run.roster[op.id] = op;
    panel.sync(view);
    if (!panel.observed) return 9;
    Training t(panel.catalog, p, &*panel.observed);
    if (t.base.atk != 700 || !t.module || t.ranks[2] != 10) return 9;
    view.run.roster[op.id].level = 30;
    panel.sync(view);
    Training low(panel.catalog, p, &*panel.observed);
    if (low.level != 30 || low.module) return 10;
    panel.catalog.stages.push_back({"rogue_5","ro5_sv_1","Sky","path/level_sv",0,false,false,{}});
    view.run.focus = "ro5_sv_1";
    panel.sync(view);
    if (panel.stage != 1 || panel.kind != Kind::sky || !panel.floor_source.empty()) return 11;
    panel.manual_floor = true; panel.floor = 3;
    panel.sync(view);
    if (!panel.manual_floor || panel.floor != 3) return 15;
    view.run.floor = 4; view.run.started = 78;
    panel.sync(view);
    if (panel.manual_floor || panel.floor != 4 || panel.floor_source.empty()) return 16;
    view.run.floor.reset();
    auto& deck = view.run.roster.at(op.id);
    deck.ranks = {}; deck.skills_read = false;
    view.battle = view.run.in_battle = true;
    view.run.level_id = "level_sv"; view.run.focus.clear();
    panel.sync(view);
    if (panel.stage != 1 || panel.floor != 4 || !panel.observed || panel.observed->ranks[1] != 8) return 12;
    panel.catalog.stages.push_back({"rogue_5","ro5_sv_1_b","Sky","path/level_sv",0,false,false,{}});
    if (panel.catalog.match(view.run) != -1) return 13;
    view.battle = view.run.in_battle = false;
    view.run.roster.clear();
    panel.sync(view);
    if (panel.observed || Training(panel.catalog,p,nullptr).base.atk != 630) return 14;
    panel.triggers.enabled["switch"] = true;
    panel.selected = "char_1013_chen2";
    panel.sync(view);
    if (panel.triggers.enabled.contains("switch")) return 18;
    panel.selected = op.id; panel.sync(view);
    if (!panel.triggers.enabled.at("switch")) return 19;
    view.run.started = 79;
    panel.sync(view);
    if (panel.floor || !panel.floor_source.empty() || !panel.triggers.enabled.empty()) return 17;
    if (argc == 2) {
        panel.catalog.load(std::filesystem::path(argv[1]));
        if (!panel.catalog.error.empty()) return 20;
        for (auto id : {"char_4195_radian", "char_1050_chen3", "char_2023_ling"}) {
            panel.selected = id;
            Operator unit{id, panel.catalog.ops.at(id).name, panel.catalog.ops.at(id).role};
            unit.level = 90; unit.phase = 2; unit.trust = 50; unit.potential = 1;
            unit.skills_read = true; unit.ranks = {7, 10, 9};
            if (unit.id == "char_4195_radian") unit.set_module("uniequip_003_radian",3,"本局队伍");
            view.run.roster[id] = unit;
            view.battle = false;
            panel.sync(view);
            view.battle = true;
            auto& item = view.run.roster[id];
            item.module_read = false; item.module.clear(); item.module_level = 0;
            panel.sync(view);
            if (unit.module_read && (!panel.observed || panel.observed->module_level != 3)) return 21;
            ImGui::NewFrame();
            ImGui::SetNextWindowSize({810, 535});
            ImGui::Begin("test");
            panel.damage(view, &unit);
            panel.combat(view, &unit);
            ImGui::End();
            ImGui::Render();
            if (ImGui::GetDrawData()->TotalVtxCount < 100) return 22;
            item.module_read = true;
            panel.sync(view);
            if (panel.observed->module_level) return 23;
        }
    }
    ImGui::DestroyContext();
    std::puts("IS Stats: populated ImGui window and 5 panels passed");
    return 0;
}
