// Exercises populated tabs without launching a client, a window, or a graphics device.
#include "../plugins/is_stats/panel.h"
#include <imgui.h>

#include <cstdio>

using namespace ark::is_stats;

int wmain() {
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
    view.run.sources = {
        {"rogue_5_relic_legacy_24", "显圣吊坠", "", 1,
         {{"char_attribute_mul", {{"atk", .15}}, {{"selector.buildable", "ranged"}}}}},
        {"rogue_5_relic_legacy_20", "军团护心镜", "", 1, {{"char_attribute_mul", {{"def", .25}}}}},
        {"unknown", "conditional", "", 1, {{"custom_condition"}}}
    };
    Operator op{"char_103_angel", "能天使", {"sniper", "ranged"}, "skchr_angel_3", true};
    op.interval = 1.;
    op.raw = {1673, 621, 201, 0, 100};
    op.current = {1840.3, 658.26, 201, 0, 112};
    view.units[op.id] = op;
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
    for (int page = 0; page < 6; ++page) {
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
            case 5: panel.row = 0; panel.input.preset(p.skills[0]); panel.damage(view, &op); break;
            }
            ImGui::End();
            ImGui::Render();
        }
        if (panel.selected != op.id || ImGui::GetDrawData()->TotalVtxCount < 100) return 2;
    }
    if (panel.stage != 0 || panel.input.atk != 630 || panel.input.hits != 5) return 3;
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
    if (std::abs(panel.projected(view.run, 0).hp - 2380.) > .001) return 8;
    view.run.topic = "rogue_5";
    op.phase = 2; op.level = 90; op.potential = 4; op.trust = 50;
    op.skill_index = 3; op.skill_rank = 10; op.module = "Y"; op.module_level = 3;
    p.potential[4] = {27,0}; p.modules.push_back({"Y","module",3,60,{43,0}});
    p.references.push_back({p.skills[0],1,"test"});
    view.run.roster[op.id] = op;
    panel.sync(view);
    if (!panel.observed || panel.input.atk != 700 || panel.input.hits != 5 || panel.reference != 0) return 9;
    view.run.roster[op.id].level = 30;
    panel.sync(view);
    if (panel.level != 30 || panel.module != -1) return 10;
    panel.catalog.stages.push_back({"rogue_5","ro5_sv_1","Sky","path/level_sv",0,false,false,{}});
    view.run.focus = "ro5_sv_1";
    panel.sync(view);
    if (panel.stage != 1 || panel.kind != Kind::sky) return 11;
    view.battle = view.run.in_battle = true;
    view.run.level_id = "level_sv"; view.run.focus.clear();
    panel.sync(view);
    if (panel.stage != 1) return 12;
    panel.catalog.stages.push_back({"rogue_5","ro5_sv_1_b","Sky","path/level_sv",0,false,false,{}});
    if (panel.catalog.match(view.run) != -1) return 13;
    view.battle = view.run.in_battle = false;
    view.run.roster.clear();
    panel.sync(view);
    if (panel.observed || panel.potential != 1 || panel.input.atk != 630) return 14;
    ImGui::DestroyContext();
    std::puts("IS Stats: populated ImGui window and 4 panels passed");
    return 0;
}
