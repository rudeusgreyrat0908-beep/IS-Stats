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
    DamageLog log;
    view.run.topic = "rogue_5";
    view.run.in_battle = true;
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
    panel.target = 21;
    ArkEventV1 event;
    event.battle = event.sequence = 1;
    event.kind = ARK_BATTLE_START;
    log.consume(event);
    event.kind = ARK_DAMAGE;
    event.damage_type = ARK_DAMAGE_PHYSICAL;
    event.game_time = 3;
    event.calculated_damage = event.actual_damage = 200;
    ++event.sequence;
    std::snprintf(event.actor_id, sizeof(event.actor_id), "%s", op.id.c_str());
    log.consume(event);
    log.begin_segment();
    for (int page = 0; page < 4; ++page) {
        for (int tick = 0; tick < 3; ++tick) {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({10, 10});
            ImGui::SetNextWindowSize({810, 535});
            ImGui::Begin("test");
            switch (page) {
            case 0: panel.draw(view, log, true); break;
            case 1: panel.bonuses(view.run, &op); break;
            case 2: panel.damage(view, log, &op); break;
            case 3: panel.enemies(view); break;
            }
            ImGui::End();
            ImGui::Render();
        }
        if (panel.selected != op.id || ImGui::GetDrawData()->TotalVtxCount < 100) return 2;
    }
    ImGui::DestroyContext();
    std::puts("IS Stats: populated ImGui window and 3 panels passed");
    return 0;
}
