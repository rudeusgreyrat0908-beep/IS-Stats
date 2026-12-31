#include "panel.h"

#include <imgui.h>
#include <cstdio>
#include <set>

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

void detail(const Source& source, const std::vector<State>& states, bool pending_only) {
    if (pending_only && std::find(states.begin(), states.end(), State::conditional) == states.end())
        return;
    const auto counted = std::count(states.begin(), states.end(), State::counted);
    const auto pending = std::count(states.begin(), states.end(), State::conditional);
    std::string title = source.name.empty() ? source.id : source.name;
    if (states.empty()) title += "    无可折算词条";
    if (source.owned) title += "    层数 " + std::to_string(source.layer);
    if (counted) title += "    已计 " + std::to_string(counted);
    if (pending) title += "    未折算 " + std::to_string(pending);
    if (!pending && !counted && !states.empty()) title += "    未计入";
    if (!ImGui::TreeNodeEx("src", ImGuiTreeNodeFlags_SpanAvailWidth, "%s", title.c_str())) return;
    ImGui::TextDisabled("%s", source.id.c_str());
    if (!source.usage.empty()) ImGui::TextWrapped("%s", source.usage.c_str());
    for (size_t i = 0; i < states.size(); ++i) {
        const auto s = states[i];
        const auto label = s == State::counted ? "已计入" : s == State::mismatch ? "范围外" :
                           s == State::inactive ? "未激活" : "未折算";
        ImGui::TextColored(s == State::counted ? teal : s == State::conditional ? gold : grey,
                           "%s", label);
        ImGui::SameLine();
        if (s == State::conditional) {
            ImGui::TextWrapped("%s", reason(source.effects[i]));
            ImGui::Indent();
            ImGui::TextWrapped("%s", parameters(source.effects[i]).c_str());
            ImGui::Unindent();
        } else ImGui::TextWrapped("%s", parameters(source.effects[i]).c_str());
    }
    ImGui::TreePop();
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
        target = 0;
        extra_hp = 100;
        enemy_search[0] = 0;
    }
}

void Panel::load_profile(const Profile& p) {
    const auto& frame = p.phases.at(phase);
    level = std::clamp(level, 1, frame.level);
    input.atk = float(frame.attack(level, trust));
    input.time = float(frame.time);
    input.speed = float(frame.speed + frame.trust_speed * trust / 50.);
    input.apply_stats = true;
}

void Panel::sync(const Snapshot& data) {
    const auto& run = data.run;
    if (topic != run.topic) {
        topic = run.topic;
        focus.clear();
        loaded.clear();
        selected.clear();
        target = 0;
        input = {};
        preset.clear();
        follow = true;
        auto_grade = true;
        grade = 0;
        choose_stage(-1);
    }
    if (in_battle != data.battle) {
        in_battle = data.battle;
        target = 0;
        row = -1;
        if (follow) { choose_stage(-1); focus.clear(); }
    }
    if (follow && !data.battle && focus != run.focus) {
        focus = run.focus;
        choose_stage(catalog.match(run));
        open_node = !focus.empty();
    }
    if (auto_grade && run.grade) grade = std::clamp(*run.grade, 0, 100);
    if (target && std::none_of(data.enemies.begin(), data.enemies.end(),
        [&](const auto& e) { return e.uid == target; })) target = 0;
    if (selected.empty()) {
        for (const auto& [id, op] : run.roster)
            if (id.starts_with("char_")) { selected = id; break; }
        if (selected.empty() && !data.units.empty()) selected = data.units.begin()->first;
    }
    if (loaded == selected) return;
    loaded = selected;
    preset.clear();
    input = {};
    if (catalog.ops.contains(selected)) {
        const auto& p = catalog.ops.at(selected);
        auto owned = run.roster.find(selected);
        const auto* op = owned == run.roster.end() ? nullptr : &owned->second;
        phase = op && p.phases.contains(op->phase) ? op->phase : p.phases.rbegin()->first;
        level = op && op->level > 0 ? op->level : p.phases.at(phase).level;
        trust = op && op->favor >= 0 ? catalog.favor(op->favor) : 50;
        input.type = p.role.profession == "caster" ? 1 : 0;
        load_profile(p);
    } else if (auto* op = find_op(data, selected); op && op->deployed) {
        input.atk = float(op->current[1]);
        input.time = float(op->interval);
        input.apply_stats = false;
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
        if (id.empty()) return std::string("手动面板 / 选择干员");
        if (ids.contains(id) || !catalog.ops.contains(id)) return describe(data, id);
        return catalog.ops.at(id).name + "    " + id;
    };
    ImGui::SetNextItemWidth(-95);
    if (ImGui::BeginCombo("选择干员", label(selected).c_str(), ImGuiComboFlags_HeightLarge)) {
        ImGui::InputTextWithHint("##op", "按名称或 ID 搜索", op_search, sizeof(op_search));
        const auto query = lower(op_search);
        auto option = [&](const auto& id) {
            auto name = label(id);
            if (lower(name).find(query) != std::string::npos && ImGui::Selectable(name.c_str(), selected == id))
                selected = id;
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
        if (ImGui::BeginTabItem("理论 DPS")) {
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
    const auto report = calculate(run, role);
    if (table("bonuses", {"战前及全局词条", "固定值", "百分比", "独立倍率"})) {
        for (const auto& [key, a] : report.attributes) {
            const auto name = key.starts_with("enemy.") ?
                std::string("敌人") + attr_name(key.substr(6)) : std::string(attr_name(key));
            cell("%s", name.c_str());
            cell("%+.3g", a.flat);
            cell("%+.2f%%", a.percent * 100.);
            cell("%.3f x", a.scale);
        }
        ImGui::EndTable();
    }
    if (report.attributes.empty()) ImGui::TextDisabled("当前筛选下没有可直接汇总的词条。");
    ImGui::TextDisabled("属性按 (基础 + 固定值) × (1 + 百分比) × 独立倍率估算。展开未折算项可查看原因。");
    ImGui::Separator();
    ImGui::SetNextItemWidth(225);
    ImGui::InputTextWithHint("##find", "搜索藏品名称或 ID", relic_search, sizeof(relic_search));
    ImGui::SameLine();
    ImGui::Checkbox("只看未折算", &pending_only);
    ImGui::SameLine();
    ImGui::TextColored(gold, "%d 条效果未折算，不计入合计", report.pending);
    const auto query = lower(relic_search);
    for (size_t i = 0; i < run.sources.size(); ++i) {
        const auto& src = run.sources[i];
        if (!query.empty() && lower(src.name + src.id).find(query) == std::string::npos) continue;
        ImGui::PushID(static_cast<int>(i));
        detail(src, report.states[i], pending_only);
        ImGui::PopID();
    }
}

Enemy Panel::projected(const Run& run, int index) const {
    const auto& s = catalog.stages.at(stage);
    const bool same = s.topic == run.topic;
    return preview(s.rows.at(index), s, grade,
                   same && !run.in_battle ? calculate(run, {}) : BonusReport{}, extra_hp / 100.);
}

void Panel::nodes(const Snapshot& data) {
    const Run& run = data.run;
    if (!run.warning.empty()) ImGui::TextWrapped("%s", run.warning.c_str());
    if (catalog.stages.empty()) {
        ImGui::TextDisabled("请在框架根目录放入 is_stats.tsv，重新加载插件。");
        return;
    }
    if (ImGui::Checkbox("跟随选中节点", &follow) && follow) {
        focus = run.focus;
        choose_stage(catalog.match(run));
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
            if (lower(s.name + s.id + s.level + s.topic).find(query) == std::string::npos) continue;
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
    grade = std::clamp(grade, 0, 100);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100);
    ImGui::DragFloat("额外生命倍率", &extra_hp, 1, 1, 5000, "%.1f%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    ImGui::Checkbox("列出备用敌人", &show_all);
    ImGui::TextWrapped("关卡生命已含地图与紧急词条。预估上限另计已支持的难度和地图页藏品。层数、特殊首领机制及部分环境效果需手动补正。");
    if (run.in_battle) ImGui::TextColored(gold, "战斗中手选预览不套用本场效果。在场单位请看「在场血量」。");
    ImGui::TextDisabled("点击一行带入理论 DPS。随机、隐藏组和备用单位可能不会出现。");
    if (table("nodehp", {"敌人", "来源", "关卡生命", "预估上限", "防御", "法抗"})) {
        auto report = s.topic == run.topic && !run.in_battle ? calculate(run, {}) : BonusReport{};
        for (int i = 0; i < static_cast<int>(s.rows.size()); ++i) {
            auto& base = s.rows[i];
            if (!show_all && !base.spawn) continue;
            auto e = preview(base, s, grade, report, extra_hp / 100.);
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
    const auto report = calculate(data.run, op ? op->role : Role{});
    auto field = [](const char* name, float& value, float low, float high, const char* format = "%.1f") {
        ImGui::SetNextItemWidth(100);
        ImGui::DragFloat(name, &value, (high <= 10 ? .01f : 1.f), low, high, format, ImGuiSliderFlags_AlwaysClamp);
    };
    if (catalog.ops.contains(selected)) {
        const auto& p = catalog.ops.at(selected);
        bool changed = false;
        ImGui::SetNextItemWidth(85);
        const auto label = "精英 " + std::to_string(phase);
        if (ImGui::BeginCombo("##phase", label.c_str())) {
            for (const auto& [id, stats] : p.phases) {
                if (ImGui::Selectable(("精英 " + std::to_string(id)).c_str(), phase == id)) {
                    phase = id;
                    level = stats.level;
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(115);
        changed |= ImGui::SliderInt("等级", &level, 1, p.phases.at(phase).level, "%d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110);
        changed |= ImGui::SliderInt("信赖档位", &trust, 0, 50, "%d / 50", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SameLine();
        if (ImGui::Button("恢复基础面板") || changed) load_profile(p);
        ImGui::TextDisabled("读取到练度时以本局为初值，缺失时用满级满信赖。天赋、潜能、模组需补入面板。");
    }
    if (op && op->deployed && op->interval > 0) {
        if (ImGui::Button("取一次场上面板")) {
            input.atk = float(op->current[1]);
            input.time = float(op->interval * op->current[4] / 100.);
            input.speed = float(op->current[4]);
            input.apply_stats = false;
            input.skill_atk = input.skill_speed = input.skill_time = 0;
            preset.clear();
        }
        ImGui::SameLine();
        if (ImGui::TreeNode("场上面板详情")) { live_stats(*op); ImGui::TreePop(); }
        if (op->active) ImGui::TextColored(gold, "当前处于技能中，取值后请勿重复叠加同一技能。");
    }
    field("面板攻击", input.atk, 0, 1e7f);
    ImGui::SameLine(); field("基础间隔 (秒)", input.time, .01f, 10, "%.3f");
    ImGui::SameLine(); field("攻击速度", input.speed, 1, 1000);
    ImGui::Checkbox("套用已折算的干员属性", &input.apply_stats);
    ImGui::SameLine(); ImGui::Checkbox("套用已折算的敌方易伤", &input.apply_damage);
    if (report.pending) {
        ImGui::SameLine();
        ImGui::TextColored(gold, "有 %d 条未折算", report.pending);
    }
    Enemy e;
    const Enemy* live = nullptr;
    for (const auto& unit : data.enemies) if (target && target == unit.uid) live = &unit;
    if (live || (stage >= 0 && row >= 0)) {
        e = live ? *live : projected(data.run, row);
        ImGui::TextColored(teal, "%s  %s     HP %.0f   防御 %.1f   法抗 %.1f",
                           live ? "在场" : "节点预估", e.name.c_str(), live ? e.hp : e.max_hp, e.def, e.mr);
        ImGui::SameLine();
        if (ImGui::SmallButton("改用手填")) { target = 0; row = -1; }
    } else {
        field("目标防御", defense, 0, 1e7f);
        ImGui::SameLine(); field("目标法抗", resistance, -100, 100);
        ImGui::SameLine(); field("目标 HP", hp, 0, 1e9f, "%.0f");
        e.def = defense; e.mr = resistance; e.hp = hp;
        ImGui::TextDisabled("手填最终防御、法抗，或到节点预览和在场血量选择目标。");
    }
    ImGui::SeparatorText("单体技能参数");
    ImGui::SetNextItemWidth(115);
    ImGui::Combo("伤害类型", &input.type, "物理\0法术\0真实\0");
    if (catalog.ops.contains(selected) && !catalog.ops.at(selected).skills.empty()) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(235);
        if (ImGui::BeginCombo("载入预设", preset.empty() ? "选择技能和等级" : preset.c_str())) {
            for (auto& skill : catalog.ops.at(selected).skills) {
                auto label = "S" + std::to_string(skill.index) + " " + skill.name + "  Lv." + std::to_string(skill.rank);
                if (ImGui::Selectable(label.c_str(), label == preset)) {
                    input.preset(skill);
                    preset = label;
                }
            }
            ImGui::EndCombo();
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("清空技能修正")) {
        const Scenario before = input;
        input = {};
        input.atk = before.atk; input.speed = before.speed; input.time = before.time;
        input.apply_stats = before.apply_stats; input.apply_damage = before.apply_damage;
        input.type = before.type;
        preset.clear();
    }
    field("攻击加成 %", input.skill_atk, -100, 5000);
    ImGui::SameLine(); field("间隔变化 (秒)", input.skill_time, -10, 10, "%+.3f");
    ImGui::SameLine(); field("攻速变化", input.skill_speed, -600, 600, "%+.1f");
    field("每段攻击倍率 %", input.power, 0, 10000);
    ImGui::SameLine(); field("伤害倍率 %", input.damage, 0, 10000);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(95);
    ImGui::InputInt("每次段数", &input.hits);
    input.hits = std::clamp(input.hits, 1, 999);
    field("持续 (秒)", input.duration, 0, 3600);
    ImGui::SameLine(); field("空窗 (秒)", input.cooldown, 0, 3600);
    const auto normal = solve(input, e, report, false);
    const auto skill = solve(input, e, report, true);
    if (normal.interval <= 0 || skill.interval <= 0 || input.atk <= 0) {
        ImGui::TextColored(gold, "请设置正的面板攻击与有效攻击间隔。");
        return;
    }
    if (table("theory", {"阶段", "攻击力", "攻速", "间隔 / 秒", "减伤后每段", "单次总伤", "对单 DPS"})) {
        auto line = [&](const char* name, const Output& out) {
            cell("%s", name); cell("%.1f", out.atk); cell("%.1f", out.speed);
            cell("%.3f", out.interval); cell("%.2f", out.per_hit); cell("%.2f", out.volley);
            ImGui::TableNextColumn();
            ImGui::TextColored(teal, "%.2f", out.dps);
        };
        line("普攻", normal);
        line("技能", skill);
        ImGui::EndTable();
    }
    ImGui::TextColored(teal, "技能期总伤约 %.1f    循环 DPS %.2f    技能最终伤害倍率 %.3f",
        skill.dps * input.duration, cycle(normal, skill, input.duration, input.cooldown), skill.scale);
    if (e.hp > 0 && skill.volley > 0)
        ImGui::Text("持续按技能输出，击倒目标需 %.0f 次攻击，等效耗时 %.2f 秒。", std::ceil(e.hp / skill.volley),
                    std::ceil(e.hp / skill.volley) * skill.interval);
    ImGui::TextWrapped("按连续攻击计算，普攻默认同类型单段，空窗持续普攻。预设空窗按每秒回复 1 技力。未模拟前摇、帧取整、闪避、召唤、额外伤害和阶段转换。");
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
