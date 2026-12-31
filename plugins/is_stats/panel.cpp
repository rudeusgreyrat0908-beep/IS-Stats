#include "panel.h"

#include <imgui.h>
#include <cstdio>
#include <set>
#include <string_view>

namespace ark::is_stats {
namespace {

constexpr ImVec4 teal{.34f, .90f, .79f, 1};
constexpr ImVec4 gold{1, .78f, .36f, 1};
constexpr ImVec4 grey{.65f, .71f, .78f, 1};
constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
    ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp;

bool table(const char* name, std::initializer_list<const char*> columns) {
    if (!ImGui::BeginTable(name, static_cast<int>(columns.size()), flags)) return false;
    for (auto* column : columns) ImGui::TableSetupColumn(column);
    ImGui::TableHeadersRow();
    return true;
}

template<class... Args>
void cell(const char* format, Args... args) {
    ImGui::TableNextColumn();
    ImGui::Text(format, args...);
}


const Operator* find_op(const Snapshot& view, const std::string& id) {
    auto live = view.units.find(id);
    if (live != view.units.end() && live->second.deployed) return &live->second;
    auto owned = view.run.roster.find(id);
    if (owned != view.run.roster.end()) return &owned->second;
    return live == view.units.end() ? nullptr : &live->second;
}

std::string describe(const Snapshot& view, const std::string& id) {
    auto* op = find_op(view, id);
    if (!op || op->name.empty()) return id;
    return op->name + (op->deployed ? "  ·  在场" : "") + "   " + id;
}

std::string parameters(const Effect& effect) {
    std::string value = effect.key;
    for (const auto& [k, v] : effect.strings) value += "   " + k + "=" + v;
    for (const auto& [k, v] : effect.numbers) {
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%.6g", v);
        value += "   " + k + "=" + buf;
    }
    if (effect.active_layer) value += "   生效层数 " + std::to_string(*effect.active_layer);
    return value;
}

void detail(const Source& source, const std::vector<State>& states) {
    std::string title = source.name.empty() ? source.id : source.name;
    if (source.owned && source.layer > 1) title += "  ×" + std::to_string(source.layer);
    std::set<Group> tags;
    for (const auto& effect : source.effects) tags.insert(classify(effect));
    if (tags.empty()) tags.insert(Group::explore);
    for (auto tag : tags) title += std::string("    ") + group_name(tag);
    if (!ImGui::TreeNodeEx("src", ImGuiTreeNodeFlags_SpanAvailWidth, "%s", title.c_str())) return;
    if (!source.usage.empty()) ImGui::TextWrapped("%s", source.usage.c_str());
    for (size_t i = 0; i < states.size(); ++i) {
        const auto state = states[i];
        const auto& e = source.effects[i];
        const char* label = state == State::counted ? "计入面板" : state == State::mismatch ? "其他对象" :
            state == State::inactive ? "当前未激活" : state == State::exploration ? "探索收益" :
            state == State::timed ? "按场景计算" : state == State::triggered ? "条件未开启" : "机制说明";
        ImGui::TextColored(state == State::counted || state == State::timed ? teal : grey,
                           "%s  ·  %s", group_name(classify(e)), label);
        if (state == State::conditional || state == State::triggered || state == State::timed) {
            ImGui::SameLine();
            ImGui::TextWrapped("%s", reason(e));
        }
    }
    if (ImGui::TreeNode("词条参数")) {
        ImGui::TextDisabled("%s", source.id.c_str());
        for (const auto& effect : source.effects)
            ImGui::TextWrapped("%s", parameters(effect).c_str());
        ImGui::TreePop();
    }
    ImGui::TreePop();
}

void switches(const Run& run, const BonusReport& report, Conditions& choices) {
    if (report.switches.empty()) return;
    ImGui::SeparatorText("条件藏品 · 勾选计入当前干员");
    std::set<std::string> listed;
    for (auto& src : run.sources) {
        auto found = report.switches.find(src.id);
        if (found == report.switches.end() || !listed.insert(src.id).second) continue;
        ImGui::PushID(src.id.c_str());
        auto on = found->second.on;
        if (ImGui::Checkbox(src.name.empty() ? src.id.c_str() : src.name.c_str(), &on))
            choices.enabled[src.id] = on;
        if (ImGui::IsItemHovered() && !src.usage.empty()) ImGui::SetTooltip("%s", src.usage.c_str());
        auto cap = report.stack_caps.find(src.id);
        if (on && cap != report.stack_caps.end()) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(95);
            int& n = choices.stacks.try_emplace(src.id, 1).first->second;
            ImGui::InputInt("层##stack", &n);
            n = std::clamp(n, 1, cap->second);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("  %s", found->second.hint.c_str());
        ImGui::PopID();
    }
}

void live_stats(const Operator& op) {
    ImGui::Text("攻击间隔 %.3f 秒", op.interval);
    if (!op.skill.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(op.active ? teal : grey, "   %s    %s", op.skill.c_str(),
                           op.active ? "技能中" : "未开启");
    }
    if (table("panel", {"属性", "入场", "当前", "战中变化", "变化率"})) {
        for (size_t i = 0; i < op.current.size(); ++i) {
            const auto delta = op.current[i] - op.raw[i];
            cell("%s", Operator::labels[i]);
            cell("%.2f", op.raw[i]);
            cell("%.2f", op.current[i]);
            cell("%+.2f", delta);
            if (op.raw[i]) cell("%+.1f%%", 100 * delta / op.raw[i]);
            else cell("%s", "--");
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("入场面板已含战前调整。战中变化包含技能、天赋和环境效果。");
}

} // namespace

void Panel::choose_stage(int index) {
    if (stage != index) {
        stage = index;
        row = -1;
        floor = 0;
        floor_source.clear();
        manual_floor = false;
        target = 0;
        extra_hp = 100;
        enemy_search[0] = 0;
    }
}

void Panel::resolve_floor(const Run& run) {
    const Stage* node = stage >= 0 ? &catalog.stages.at(stage) : nullptr;
    const int from_id = node ? stage_floor(*node) : 0;
    const bool fixed = node && (node->kind() == Kind::sky || node->kind() == Kind::omen);
    int found = 0;
    std::string origin;
    if (from_id && (fixed || !follow)) { found = from_id; origin = "关卡"; }
    else if (run.floor && *run.floor > 0 && *run.floor <= 7) {
        found = *run.floor;
        origin = run.floor_source.empty() ? "当前地图" : run.floor_source;
    } else if (from_id) { found = from_id; origin = "关卡"; }
    else if (node && (node->kind() == Kind::sky || node->kind() == Kind::resident || run.in_battle)
             && last_floor && run.started && started == run.started) {
        found = last_floor; origin = "本局入口";
    }
    if (found) {
        floor = node ? effective_floor(*node, found) : found;
        floor_source = origin;
        manual_floor = false;
    } else if (!manual_floor) {
        floor = 0;
        floor_source.clear();
    }
}

void Panel::sync(const Snapshot& data) {
    const auto& run = data.run;
    if (topic != run.topic || (run.started && started && started != run.started)) {
        topic = run.topic;
        focus.clear();
        loaded.clear();
        selected.clear();
        target = 0;
        started = 0;
        last_floor = 0;
        map_roster.clear();
        choices.clear();
        follow = true;
        auto_grade = true;
        grade = -1; floor = 0; manual_floor = false; floor_source.clear();
        triggers = {}; observed.reset(); kind = Kind::ordinary;
        choose_stage(-1);
    }
    if (run.started) started = run.started;
    if (run.floor && *run.floor > 0 && *run.floor <= 7 && run.floor_source != "所选区域") last_floor = *run.floor;
    if (!data.battle) {
        for (const auto& [id, op] : run.roster)
            if (op.skills_read) map_roster[id] = op;
    }
    if (in_battle != data.battle) {
        in_battle = data.battle;
        target = 0;
        row = -1;
        if (follow) { choose_stage(-1); focus.clear(); }
    }
    const auto& node = data.battle ? run.level_id : run.focus;
    if (follow && focus != node) {
        focus = node;
        choose_stage(catalog.match(run));
        open_node = !data.battle && !focus.empty();
        if (stage >= 0) kind = catalog.stages[stage].kind();
    }
    resolve_floor(run);
    if (auto_grade && run.grade) grade = std::clamp(*run.grade, 0, 100);
    if (target && std::none_of(data.enemies.begin(), data.enemies.end(),
        [&](const auto& e) { return e.uid == target; })) target = 0;
    if (selected.empty()) {
        for (const auto& [id, op] : run.roster)
            if (id.starts_with("char_")) { selected = id; break; }
        if (selected.empty() && !data.units.empty()) selected = data.units.begin()->first;
    }
    if (loaded != selected) {
        if (!loaded.empty()) choices[loaded] = triggers;
        loaded = selected;
        triggers = choices[selected];
    }
    observed.reset();
    auto owned = run.roster.find(selected);
    if (owned == run.roster.end()) return;
    observed = owned->second;
    if (data.battle && !observed->skills_read && run.started && map_roster.contains(selected)) {
        auto& before = map_roster.at(selected);
        if (before.phase == observed->phase && before.level == observed->level &&
            before.potential == observed->potential) {
            observed->skills_read = true;
            observed->ranks = before.ranks;
        }
    }
}

void Panel::draw(const Snapshot& data, bool test) {
    const auto& run = data.run;
    if (test) ImGui::TextColored(gold, "测试宿主  /  离线试算");
    const auto owned = std::count_if(run.sources.begin(), run.sources.end(),
                                     [](const Source& s) { return s.owned; });
    if (!run.topic.empty()) {
        ImGui::TextColored(teal, "%s    %s    藏品及分队 %d", run.topic.c_str(),
                           run.in_battle ? "本场输入" : "背包预估", static_cast<int>(owned));
        if (run.gold) { ImGui::SameLine(); ImGui::Text("  源石锭 %d", *run.gold); }
        if (run.hope) { ImGui::SameLine(); ImGui::Text("  希望 %d", *run.hope); }
        if (run.grade) { ImGui::SameLine(); ImGui::Text("  难度 %d", *run.grade); }
    }
    if (!data.error.empty()) ImGui::TextWrapped("读取提示  %s", data.error.c_str());
    if (!catalog.error.empty()) ImGui::TextWrapped("%s", catalog.error.c_str());
    sync(data);
    std::set<std::string> ids;
    for (const auto& [id, op] : data.units) ids.insert(id);
    for (const auto& [id, op] : run.roster) ids.insert(id);
    auto label = [&](const std::string& id) {
        if (id.empty()) return std::string("选择干员");
        if (ids.contains(id) || !catalog.ops.contains(id)) return describe(data, id);
        return catalog.ops.at(id).name + "    " + id;
    };
    bool picked = false;
    ImGui::SetNextItemWidth(-95);
    if (ImGui::BeginCombo("选择干员", label(selected).c_str(), ImGuiComboFlags_HeightLarge)) {
        ImGui::InputTextWithHint("##op", "按名称或 ID 搜索", op_search, sizeof(op_search));
        const auto query = lower(op_search);
        auto option = [&](const auto& id) {
            auto name = label(id);
            if (id == "char_1013_chen2") name += "  火陈 / 水陈";
            if (lower(name).find(query) != std::string::npos && ImGui::Selectable(name.c_str(), selected == id)) {
                selected = id;
                picked = true;
                op_search[0] = 0;
            }
        };
        for (const auto& id : ids) option(id);
        if (!catalog.ops.empty()) ImGui::SeparatorText("本地干员库 · 可选择队外干员");
        for (const auto& [id, op] : catalog.ops)
            if (!ids.contains(id)) option(id);
        ImGui::EndCombo();
    }
    sync(data);
    Operator fallback;
    const auto* op = find_op(data, selected);
    if ((!op || op->role.profession.empty()) && catalog.ops.contains(selected)) {
        auto& p = catalog.ops.at(selected);
        fallback = {selected, p.name, p.role};
        op = &fallback;
    }
    if (stage >= 0 && follow && !data.battle) {
        const auto& node = catalog.stages[stage];
        ImGui::TextColored(teal, "已选节点  %s", node.label().c_str());
    }
    if (ImGui::BeginTabBar("analysis")) {
        if (ImGui::BeginTabItem("藏品与加成")) {
            bonuses(run, op);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("理论 DPH / DPS", nullptr, picked ? ImGuiTabItemFlags_SetSelected : 0)) {
            damage(data, op);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("节点预览", nullptr, open_node ? ImGuiTabItemFlags_SetSelected : 0)) {
            nodes(data);
            ImGui::EndTabItem();
        }
        open_node = false;
        if (ImGui::BeginTabItem("在场血量")) {
            enemies(data);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void Panel::bonuses(const Run& run, const Operator* op) {
    if (run.topic.empty()) {
        ImGui::TextWrapped("等待集成战略背包或战斗数据。也可直接前往理论 DPS 或手选节点。");
        return;
    }
    if (!run.warning.empty()) ImGui::TextWrapped("部分数据缺失  %s", run.warning.c_str());
    if (!run.in_battle) ImGui::TextDisabled("地图页仅预估背包。进场后按战斗输入与实际层数更新。");
    static constexpr const char* prof_ids[] = {"", "pioneer", "warrior", "tank", "sniper",
        "caster", "medic", "support", "special", "token", "trap"};
    static constexpr const char* profs[] = {"不限职业", "先锋", "近卫", "重装", "狙击",
        "术师", "医疗", "辅助", "特种", "召唤物", "装置"};
    static constexpr const char* pos_ids[] = {"", "melee", "ranged"};
    static constexpr const char* positions[] = {"不限位置", "近战位", "远程位"};
    bool known = op && !op->role.profession.empty();
    if (known) ImGui::Checkbox("手动筛选", &filter_role);
    Role role;
    if (!known || filter_role) {
        if (known) ImGui::SameLine();
        ImGui::SetNextItemWidth(140);
        ImGui::Combo("##class", &profession, profs, IM_ARRAYSIZE(profs));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(140);
        ImGui::Combo("##tile", &position, positions, IM_ARRAYSIZE(positions));
        role = {prof_ids[profession], pos_ids[position]};
        ImGui::TextDisabled("未选择的维度只统计无该限制的效果。");
    } else {
        role = op->role;
        ImGui::SameLine();
        ImGui::Text("  按 %s 的职业和部署位置统计", op->name.c_str());
    }
    std::optional<Training> base;
    if (known && !filter_role && catalog.ops.contains(selected)) {
        base.emplace(catalog, catalog.ops.at(selected), observed ? &*observed : nullptr);
        role = catalog.ops.at(selected).role;
    }
    triggers.ammo_skills = !base || base->ammo;
    const auto report = calculate(run, role, triggers);
    using Entry = std::pair<std::string, std::string>;
    std::vector<Entry> entries;
    auto number = [](const char* fmt, double n) {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), fmt, std::abs(n) < 1e-6 ? 0. : n);
        return std::string(buffer);
    };
    auto pct = [&](double v) { return number("%+.4g%%", 100 * (v - 1)); };
    auto ratio = [&](double v) { return number("×%.3f", v); };
    auto total = [&](const std::string& label, Modifier outer, Modifier field = {}) {
        const double scale = (1 + outer.percent) * outer.scale * (1 + field.percent) * field.scale;
        const double amount = field.apply(outer.apply(0));
        auto value = std::abs(amount) < 1e-5 ? pct(scale) : number("%+.5g", amount);
        if (std::abs(amount) > 1e-5 && std::abs(scale - 1) > 1e-5) value += "  " + pct(scale);
        entries.emplace_back(label, value);
    };
    const Scenario plain = base ? base->base : Scenario{};
    auto field = report.get("field.atk");
    field.percent += report.previous_atk;
    total("攻击", report.get("atk"), field);
    entries.emplace_back("攻速", ratio(speed_ratio(plain, report)));
    total("生命上限", report.get("max_hp"), report.get("field.max_hp"));
    total("防御", report.get("def"), report.get("field.def"));
    entries.emplace_back("敌人物理易伤", pct(report.vulnerability(0)));
    entries.emplace_back("敌人法术易伤", pct(report.vulnerability(1)));
    entries.emplace_back("敌人真实易伤", pct(report.vulnerability(2)));
    entries.emplace_back("敌人元素易伤", pct(report.get("enemy.element").scale));
    if (report.get("enemy.resist").scale != 1)
        entries.emplace_back("敌人物法减伤", pct(2 - report.get("enemy.resist").scale));
    for (int rank : {1,2}) for (auto& [key,value] : report.ranked[rank]) {
        const std::string name = std::string(rank == 1 ? "精英" : "领袖") + attr_name(key);
        const auto merged_stat = report.enemy_stat(rank, key);
        if (key == "attack_speed")
            entries.emplace_back(name, ratio(std::clamp(merged_stat.apply(100), 10., 600.) / 100));
        else total(name, report.get("enemy." + key), merged_stat);
    }
    for (const char* attr : {"max_hp","def","atk","move_speed","attack_speed"}) {
        const auto raw = report.get(std::string("enemy.") + attr);
        const auto change = report.get(std::string("enemy_") + attr + "_down");
        if (std::string_view(attr) == "attack_speed") {
            if (raw.flat || raw.percent || change.flat || change.percent)
                entries.emplace_back("敌人攻速", ratio(std::clamp(change.apply(raw.apply(100)), 10., 600.) / 100));
        } else if (raw.flat || raw.percent || change.flat || change.percent)
            total(std::string("敌人") + attr_name(attr), raw, change);
    }
    static const std::set<std::string> merged{
        "atk", "def", "max_hp", "attack_speed", "field.atk", "field.def", "field.max_hp",
        "field.attack_speed", "field.speed_idle", "enemy_damage_scale[phy]", "enemy_damage_scale[mag]",
        "enemy_damage_scale[pure]", "enemy.incoming", "enemy.element", "enemy.resist", "enemy.atk", "enemy.max_hp",
        "enemy.def", "enemy.attack_speed", "enemy.move_speed", "enemy_atk_down", "enemy_max_hp_down",
        "enemy_def_down", "enemy_attack_speed_down", "enemy_move_speed_down"
    };
    for (const auto& [key, a] : report.attributes) {
        if (merged.contains(key)) continue;
        const auto name = key.starts_with("enemy.") && key != "enemy.ep" ?
            std::string("敌人") + attr_name(key.substr(6)) : std::string(attr_name(key));
        if (key == "def_penetrate" || key == "magic_resist_penetrate" || key == "hp_recovery_per_sec_by_max_hp_ratio")
            entries.emplace_back(name, pct(1 + a.flat));
        else total(name, a);
    }
    if (report.stacked_atk) entries.emplace_back("技能叠加攻击", pct(1 + report.stacked_atk));
    if (report.first_damage != 1) entries.emplace_back("首段伤害", ratio(report.first_damage));
    if (report.resident_hp != 1) entries.emplace_back("居民生命", ratio(report.resident_hp));
    if (report.ammo_atk) entries.emplace_back("弹药每段叠攻", pct(1 + report.ammo_atk));
    if (report.ammo_speed) {
        auto active = report;
        active.attributes["field.attack_speed"].flat += report.ammo_speed;
        entries.emplace_back("弹药初期攻速", ratio(speed_ratio(plain, active)));
    }
    if (report.ammo_refill) entries.emplace_back("补充弹药", pct(1 + report.ammo_refill));
    std::map<double, double> times;
    for (auto& b : report.opening) times[b.seconds] += b.atk;
    for (auto [time, atk] : times) entries.emplace_back(number("开技前 %.3g 秒加攻", time), pct(1 + atk));
    if (ImGui::BeginTable("bonuses", 4, flags)) {
        for (int i = 0; i < 2; ++i) {
            ImGui::TableSetupColumn("属性", 0, 1.2f);
            ImGui::TableSetupColumn("合计", 0, 1.f);
        }
        ImGui::TableHeadersRow();
        for (const auto& [label, value] : entries) {
            cell("%s", label.c_str());
            ImGui::TableNextColumn();
            ImGui::TextColored(teal, "%s", value.c_str());
        }
        ImGui::EndTable();
    }
    switches(run, report, triggers);
    ImGui::Separator();
    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##find", "搜索名称、说明或 ID", relic_search, sizeof(relic_search));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(175);
    if (ImGui::BeginCombo("##filter", group_name(filter))) {
        for (int i = 0; i <= int(Group::explore); ++i) {
            auto g = static_cast<Group>(i);
            const auto total = std::count_if(run.sources.begin(), run.sources.end(),
                [&](const Source& src) { return belongs(src, g); });
            const auto label = std::string(group_name(g)) + "  " + std::to_string(total);
            if (ImGui::Selectable(label.c_str(), g == filter)) filter = g;
        }
        ImGui::EndCombo();
    }
    const auto query = lower(relic_search);
    for (size_t i = 0; i < run.sources.size(); ++i) {
        const auto& src = run.sources[i];
        if (!belongs(src, filter)) continue;
        if (!query.empty() && lower(src.name + src.id + src.usage).find(query) == std::string::npos) continue;
        ImGui::PushID(static_cast<int>(i));
        detail(src, report.states[i]);
        ImGui::PopID();
    }
}

Enemy Panel::projected(const Run& run, int index) const {
    const auto& s = catalog.stages.at(stage);
    const bool same = s.topic == run.topic;
    return preview(s.rows.at(index), s, grade,
                   same && !run.in_battle ? calculate(run, {}) : BonusReport{}, extra_hp / 100., floor);
}

void Panel::nodes(const Snapshot& data) {
    const Run& run = data.run;
    if (!run.warning.empty()) ImGui::TextWrapped("%s", run.warning.c_str());
    if (catalog.stages.empty()) {
        ImGui::TextDisabled("请在框架根目录放入 is_stats.tsv，重新加载插件。");
        return;
    }
    auto shortcut = [&](Kind value, const char* title) {
        if (ImGui::SmallButton(title)) {
            kind = value;
            stage_search[0] = 0;
        }
        ImGui::SameLine();
    };
    shortcut(Kind::ordinary, "全部");
    if (run.topic.empty() || run.topic == "rogue_5") {
        shortcut(Kind::sky, "洞内作战");
        shortcut(Kind::omen, "谤天等");
    }
    if (run.topic.empty() || run.topic == "rogue_6") {
        shortcut(Kind::resident, "居民作战");
        shortcut(Kind::hunt, "追猎");
    }
    ImGui::TextDisabled("筛选  %s", kind == Kind::ordinary ? "全部" : kind_name(kind));
    if (run.alternatives.size() > 1) {
        ImGui::TextDisabled("本节点可选战斗");
        for (auto& id : run.alternatives) {
            for (int i = 0; i < int(catalog.stages.size()); ++i) {
                auto& s = catalog.stages[i];
                if (s.topic != run.topic || s.id != id || s.variant) continue;
                if (ImGui::SmallButton(s.label().c_str())) { choose_stage(i); follow = false; }
                break;
            }
        }
    }
    if (ImGui::Checkbox("跟随选中节点", &follow) && follow) {
        focus = data.battle ? run.level_id : run.focus;
        choose_stage(catalog.match(run));
        kind = stage >= 0 ? catalog.stages[stage].kind() : Kind::ordinary;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(190);
    ImGui::InputTextWithHint("##stage", "搜索名称或关卡 ID", stage_search, sizeof(stage_search));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    const auto label = stage >= 0 ? catalog.stages[stage].label() : "手动选择战斗";
    if (ImGui::BeginCombo("##list", label.c_str(), ImGuiComboFlags_HeightLarge)) {
        const auto query = lower(stage_search);
        for (int i = 0; i < static_cast<int>(catalog.stages.size()); ++i) {
            auto& s = catalog.stages[i];
            if (!run.topic.empty() && run.topic != s.topic) continue;
            if (kind != Kind::ordinary && s.kind() != kind) continue;
            if (lower(s.label() + s.level + s.topic).find(query) == std::string::npos) continue;
            ImGui::PushID(i);
            if (ImGui::Selectable(s.label().c_str(), stage == i)) {
                choose_stage(i);
                follow = false;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (stage < 0) {
        if (!run.focus.empty()) ImGui::TextColored(gold, "索引未找到 %s，请手选关卡。", run.focus.c_str());
        else ImGui::TextWrapped("在地图上选中战斗，保持关卡详情打开。未识别时可搜索并手选，选完勾选「跟随选中节点」恢复自动识别。");
        return;
    }
    const auto& s = catalog.stages[stage];
    ImGui::TextDisabled("%s", s.level.c_str());
    if (follow && stage + 1 < static_cast<int>(catalog.stages.size()) &&
        catalog.stages[stage + 1].id == s.id)
        ImGui::TextColored(gold, "此节点有替换地图，当前按基础版本预览。可在上方切换版本。");
    if (run.grade) {
        ImGui::Checkbox("使用本局难度", &auto_grade);
        ImGui::SameLine();
    }
    ImGui::SetNextItemWidth(92);
    ImGui::BeginDisabled(auto_grade && run.grade.has_value());
    ImGui::InputInt("难度", &grade);
    ImGui::EndDisabled();
    grade = std::clamp(grade, -1, s.topic == "rogue_6" ? 16 : 18);
    resolve_floor(run);
    ImGui::SameLine();
    if (!floor_source.empty()) {
        ImGui::TextColored(teal, "第 %d 层 · %s", floor, floor_source.c_str());
    } else if (floor_rate(s, grade) > 0) {
        ImGui::SetNextItemWidth(85);
        if (ImGui::InputInt("层数##manual", &floor)) {
            floor = std::clamp(floor, 0, 7);
            manual_floor = floor > 0;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("未识别该区域，可填写 1 至 7 层。");
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100);
    ImGui::DragFloat("额外生命倍率", &extra_hp, 1, 1, 5000, "%.1f%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    ImGui::Checkbox("列出备用敌人", &show_all);
    if (floor_rate(s, grade) > 0 && !floor)
        ImGui::TextColored(gold, "未读到层数，请手填。当前生命值未计入层数加成。");
    else if (floor_rate(s, grade) > 0)
        ImGui::TextDisabled("%s第 %d 层    每层 +%d%%    累计生命 ×%.3f",
            manual_floor ? "手填 " : "", floor, floor_rate(s, grade), std::pow(1. + floor_rate(s, grade) / 100., floor));
    if (s.kind() == Kind::sky) {
        ImGui::Text("岁兽残识 · %s", s.id.ends_with("_dlc1") ? "今昔境" : "是非境");
        if (grade >= 0 && grade < 7)
            ImGui::TextColored(gold, "残识虚弱生效，敌人生命 ×0.50。");
    }
    if (s.kind() == Kind::resident && !run.in_battle && s.topic == run.topic) {
        const auto bonus = calculate(run, {}).resident_hp;
        if (bonus != 1) ImGui::TextColored(teal, "居民作战专属生命倍率 ×%.2f", bonus);
    }
    ImGui::TextDisabled("特殊环境、临时状态和阶段转换可能改变上限。");
    if (run.in_battle) ImGui::TextColored(gold, "战斗中手选预览不套用本场效果。在场单位请看「在场血量」。");
    ImGui::TextDisabled("点击一行带入理论 DPS。随机、隐藏组和备用单位可能不会出现。");
    if (table("nodehp", {"敌人", "来源", "关卡生命", "预估上限", "防御", "法抗"})) {
        auto report = s.topic == run.topic && !run.in_battle ? calculate(run, {}) : BonusReport{};
        for (int i = 0; i < static_cast<int>(s.rows.size()); ++i) {
            auto& base = s.rows[i];
            if (!show_all && !base.spawn && s.kind() == Kind::ordinary) continue;
            auto e = preview(base, s, grade, report, extra_hp / 100., floor);
            ImGui::PushID(i);
            ImGui::TableNextColumn();
            if (ImGui::Selectable(e.name.c_str(), row == i, ImGuiSelectableFlags_SpanAllColumns)) {
                row = i;
                target = 0;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s    Lv.%d", e.id.c_str(), e.level);
            cell("%s", e.spawn == 2 ? "波次" : e.spawn == 1 ? "可能出现" : "备用");
            cell("%.0f", base.max_hp);
            ImGui::TableNextColumn();
            ImGui::TextColored(teal, "%.0f", e.max_hp);
            cell("%.1f", e.def);
            cell("%.1f", e.mr);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void Panel::damage(const Snapshot& data, const Operator* op) {
    if (!catalog.ops.contains(selected)) {
        ImGui::TextWrapped("选择本局干员即可查看全部已解锁技能。需要本地 is_stats.tsv 技能索引。");
        return;
    }
    const auto& p = catalog.ops.at(selected);
    Training t(catalog, p, observed ? &*observed : nullptr);
    if (observed && !t.live) {
        ImGui::TextColored(gold, "这名干员的本局练度尚未读到。");
        return;
    }
    if (!t.live) ImGui::TextColored(gold, "队外试算 · 最高精英等级、满信赖属性、潜能 1、无模组，技能按最高等级");
    else {
        ImGui::Text("精英 %d   Lv.%d    潜能 %d    信赖属性 %d%%    基础攻击 %.0f",
                    t.phase, t.level, t.potential, t.trust * 2, t.base.atk);
        ImGui::SameLine();
        if (t.module) ImGui::Text("   %s Lv.%d", t.module->name.c_str(), t.module->level);
        else ImGui::TextDisabled("   无生效模组");
        if (!t.trust_known) ImGui::TextColored(gold, "信赖未读到，暂按 0 计算。");
        if (!observed->skills_read && std::none_of(observed->ranks.begin(), observed->ranks.end(),
            [](int n) { return n > 0; }))
            ImGui::TextColored(gold, "技能列表未读全，只显示已确认的等级。");
    }
    triggers.ammo_skills = t.ammo;
    const auto report = calculate(data.run, p.role, triggers);
    auto rows = compare_skills(p, t, report);
    ImGui::SeparatorText("单体 · 0 甲 0 抗");
    if (p.role.id == "char_1013_chen2") {
        ImGui::TextDisabled("前排目标 ×%.2f    无水地形%s    节弹 %.0f%%    二技能蓄力增加弹量",
                            t.base.basic_power, t.base.chen_y3 ? "，开技能视为有水" : "", t.base.spare_shot * 100);
    }
    auto render = [&](const char* id, const std::vector<DamageLine>& lines) {
        if (!ImGui::BeginTable(id, 7, flags)) return;
        ImGui::TableSetupColumn("技能", 0, 2.5f);
        ImGui::TableSetupColumn("练度", 0, .9f);
        ImGui::TableSetupColumn("单段 DPH", 0, 1.26f);
        ImGui::TableSetupColumn("单次合计", 0, 1.25f);
        ImGui::TableSetupColumn("间隔 / 秒", 0, 1.15f);
        ImGui::TableSetupColumn("DPS", 0, 1.40f);
        ImGui::TableSetupColumn("口径", 0, 2.15f);
        ImGui::TableHeadersRow();
        for (auto& line : lines) {
            ImGui::TableNextColumn();
            if (line.slot) ImGui::TextWrapped("S%d  %s%s", line.slot, line.name.c_str(), line.generic ? " *" : "");
            else ImGui::TextUnformatted("普攻");
            if (ImGui::IsItemHovered() && !line.text.empty()) {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(420);
                ImGui::TextUnformatted(line.text.c_str());
                if (line.total > 0) ImGui::Text("单次开技合计 %.2f", line.total);
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
            if (!line.slot) cell("%s", "—");
            else if (line.rank > 7) cell("专 %d", line.rank - 7);
            else cell("Lv.%d", line.rank);
            if (line.missing) {
                for (int i = 0; i < 5; ++i) cell("%s", "—");
                continue;
            }
            cell("%.2f", line.hit);
            cell("%.2f", line.volley);
            cell("%.3f", line.interval);
            ImGui::TableNextColumn();
            ImGui::TextColored(teal, "%.2f", line.dps);
            if (line.charged_dps && std::abs(line.dps - line.charged_dps) > .005)
                ImGui::TextWrapped("蓄力 %.2f", line.charged_dps);
            ImGui::TableNextColumn();
            if (line.hits > 1) ImGui::TextWrapped("%d 段 · %s", line.hits, line.note.c_str());
            else ImGui::TextWrapped("%s", line.note.c_str());
        }
        ImGui::EndTable();
    };
    render("skills", rows);
    switches(data.run, report, triggers);
    if (std::any_of(rows.begin(), rows.end(), [](const auto& line) { return line.generic; }))
        ImGui::TextWrapped("* 通用估算使用技能表数值。特殊天赋、召唤、额外伤害和多阶段机制可能影响结果。");
    ImGui::TextDisabled("DPH 取首次命中，单次合计包含多段。弹药按整匣平均，限时技能按持续期平均。");
    std::optional<Enemy> enemy;
    if (target) for (auto& e : data.enemies) if (e.uid == target) enemy = e;
    if (!enemy && row >= 0 && stage >= 0 && row < int(catalog.stages[stage].rows.size()))
        enemy = projected(data.run, row);
    if (enemy) {
        ImGui::Text("对 %s    防御 %.1f    法抗 %.1f", enemy->name.c_str(), enemy->def, enemy->mr);
        ImGui::SameLine();
        if (ImGui::SmallButton("取消目标")) { target = 0; row = -1; }
        render("targetskills", compare_skills(p, t, report, *enemy));
    }
    if (!data.run.roster.empty() && ImGui::TreeNode("本局干员对比 · 0 甲 0 抗")) {
        if (table("roster", {"干员", "普攻 DPS", "一技能 DPS", "二技能 DPS", "三技能 DPS"})) {
            for (auto& [id, unit] : data.run.roster) {
                if (!catalog.ops.contains(id) || !unit.level) continue;
                auto& profile = catalog.ops.at(id);
                Training train(catalog, profile, &unit);
                if (!train.live) continue;
                auto buffs = calculate(data.run, profile.role, id == selected ? triggers :
                    choices.contains(id) ? choices.at(id) : Conditions{});
                auto result = compare_skills(profile, train, buffs);
                ImGui::TableNextColumn();
                ImGui::PushID(id.c_str());
                if (ImGui::Selectable(profile.name.c_str(), id == selected, ImGuiSelectableFlags_SpanAllColumns))
                    selected = id;
                ImGui::PopID();
                for (int i = 0; i < 4; ++i) {
                    auto value = std::find_if(result.begin(), result.end(), [i](auto& l) { return l.slot == i; });
                    if (value == result.end() || value->missing) cell("%s", "—");
                    else cell("%.1f%s", value->dps, value->generic ? " *" : "");
                }
            }
            ImGui::EndTable();
        }
        ImGui::TreePop();
    }
    if (op && op->deployed && ImGui::TreeNode("在场面板")) {
        live_stats(*op);
        ImGui::TreePop();
    }
}

void Panel::enemies(const Snapshot& data) {
    ImGui::SetNextItemWidth(235);
    ImGui::InputTextWithHint("##enemy", "名称、ID 或实例编号", enemy_search, sizeof(enemy_search));
    ImGui::SameLine();
    ImGui::Checkbox("包含隐藏或暂离场单位", &hidden);
    ImGui::TextDisabled("点选一行带入理论 DPS。血量不含额外屏障。");
    std::vector<const Enemy*> rows;
    const auto query = lower(enemy_search);
    for (const auto& e : data.enemies) {
        if (e.hidden && !hidden) continue;
        if (lower(e.name + e.id + std::to_string(e.uid)).find(query) != std::string::npos)
            rows.push_back(&e);
    }
    std::sort(rows.begin(), rows.end(), [](auto* a, auto* b) {
        return a->max_hp == b->max_hp ? a->uid < b->uid : a->max_hp > b->max_hp;
    });
    if (rows.empty()) {
        ImGui::TextDisabled("没有符合条件的在场敌人。");
        return;
    }
    if (!ImGui::BeginTable("hp", 5, flags)) return;
    ImGui::TableSetupColumn("敌人 / 编号", 0, 2.3f);
    ImGui::TableSetupColumn("行, 列", 0, 1.f);
    ImGui::TableSetupColumn("当前生命 / 上限", 0, 3.4f);
    ImGui::TableSetupColumn("防御", 0, .9f);
    ImGui::TableSetupColumn("法抗", 0, .8f);
    ImGui::TableHeadersRow();
    for (const auto* e : rows) {
        ImGui::PushID(static_cast<int>(e->uid));
        ImGui::TableNextColumn();
        const auto name = (e->name.empty() ? e->id : e->name) + "  #" + std::to_string(e->uid);
        if (ImGui::Selectable(name.c_str(), target == e->uid, ImGuiSelectableFlags_SpanAllColumns))
            { target = e->uid; row = -1; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s%s", e->id.c_str(), e->hidden ? "  隐藏" : "");
        cell("%d, %d", e->row, e->col);
        ImGui::TableNextColumn();
        const double frac = e->max_hp > 0 ? e->hp / e->max_hp : 0;
        char bar[128];
        std::snprintf(bar, sizeof(bar), "%.2f / %.2f  %.1f%%", e->hp, e->max_hp, 100 * frac);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(.10f, .45f, .40f, 1));
        ImGui::ProgressBar(static_cast<float>(std::clamp(frac, 0., 1.)), {-1, 0}, bar);
        ImGui::PopStyleColor();
        cell("%.1f", e->def);
        cell("%.1f", e->mr);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

} // namespace ark::is_stats
