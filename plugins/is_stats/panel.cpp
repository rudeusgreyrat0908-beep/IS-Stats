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

void conditions(const Run& run, Conditions& c) {
    if (run.sources.empty() || !ImGui::TreeNode("藏品触发条件与资源")) return;
    ImGui::SetNextItemWidth(105);
    ImGui::SliderInt("第几次开技能", &c.uses, 1, 40, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::SliderInt("阻挡数", &c.blocked, 0, 6, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::Checkbox("首次命中", &c.fresh_enemy);
    ImGui::SameLine(); ImGui::Checkbox("首位部署", &c.first_deploy);
    ImGui::SameLine(); ImGui::Checkbox("敌方出发点", &c.on_spawn);
    ImGui::Checkbox("闪避增益中", &c.evaded);
    ImGui::SameLine(); ImGui::Checkbox("受击增益中", &c.took_hit);
    ImGui::SameLine(); ImGui::Checkbox("伺烛客", &c.candle);
    ImGui::SameLine(); ImGui::Checkbox("化境开技", &c.special_tile);
    if (run.topic == "rogue_6") {
        auto resource = [](const char* key, std::optional<int> amount, int& value) {
            if (amount) ImGui::Text("%s %d", key, *amount);
            else {
                ImGui::SetNextItemWidth(90);
                ImGui::InputInt(key, &value);
                value = std::clamp(value, 0, 100000);
            }
        };
        resource("零件", run.scrap, c.scrap);
        ImGui::SameLine(); resource("估值", run.scrap_value, c.value);
        ImGui::SameLine(); resource("空位", run.scrap && run.scrap_limit ?
            std::optional<int>(*run.scrap_limit - *run.scrap) : std::nullopt, c.free_slots);
    }
    ImGui::TextWrapped("只影响持有且适用于该干员的词条。勾选状态按全程保持计算，限时开技加攻按实际命中帧计算。");
    ImGui::TreePop();
}

struct Loadout {
    int phase, level, trust, potential, module;
    Scenario input;
    const Skill* skill = nullptr;

    Loadout(const Catalog& catalog, const Profile& p, const Operator* op) {
        phase = op && p.phases.contains(op->phase) ? op->phase : p.phases.rbegin()->first;
        level = op && op->level > 0 ? op->level : p.phases.at(phase).level;
        trust = op && op->trust >= 0 ? op->trust :
                op && op->favor >= 0 ? catalog.favor(op->favor) : 50;
        potential = op && op->potential ? op->potential : 1;
        module = -1;
        if (op) for (int i = 0; i < int(p.modules.size()); ++i) {
            const auto& m = p.modules[i];
            if (m.id == op->module && m.level == op->module_level) module = i;
        }
        auto& r = p.role;
        input.type = r.profession == "caster" || (r.profession == "support" &&
            r.branch != "craftsman" && r.branch != "supportiveranger") ||
            r.branch == "artsfghter" || r.branch == "incantationmedic" ? 1 : 0;
        if (module >= 0 && (phase < 2 || level < p.modules[module].unlock)) module = -1;
        input.training(p, phase, level, trust, potential, module >= 0 ? &p.modules[module] : nullptr);
        if (op) for (const auto& k : p.skills) {
            if (k.index == op->skill_index && k.rank == op->skill_rank) {
                skill = &k;
                input.preset(k);
                break;
            }
        }
    }
};

std::string compare_roster(const Catalog& catalog, const Run& run, const Conditions& triggers,
                           const std::string& selected) {
    if (run.roster.empty() || !ImGui::TreeNode("本局干员对比 · 0 甲 0 抗")) return {};
    std::string chosen;
    ImGui::TextWrapped("按本局练度和藏品比较对地单体伤害。点击干员可查阅技能，表内只列有对应预设的技能期 DPS。");
    if (table("roster", {"干员", "精英 / 等级", "潜能", "已选技能", "普攻 DPS", "技能期 DPS"})) {
        for (const auto& [id, op] : run.roster) {
            auto item = catalog.ops.find(id);
            if (item == catalog.ops.end() || op.level <= 0 || !item->second.phases.contains(op.phase)) continue;
            const auto& p = item->second;
            Loadout load(catalog, p, &op);
            auto buffs = calculate(run, p.role, triggers);
            auto normal = solve(load.input, {}, buffs, false);
            ImGui::PushID(id.c_str());
            ImGui::TableNextColumn();
            if (ImGui::Selectable(p.name.c_str(), id == selected, ImGuiSelectableFlags_SpanAllColumns))
                chosen = id;
            cell("精%d / %d", load.phase, load.level);
            cell("%d", load.potential);
            if (op.skill_rank > 0) cell("S%d Lv.%d", op.skill_index, op.skill_rank);
            else cell("%s", "普攻");
            cell("%.1f", normal.dps);
            if (load.skill) cell("%.1f", window(load.input, {}, buffs).dps);
            else cell("%s", op.skill_rank > 0 ? "查看技能" : "—");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::TreePop();
    return chosen;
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
    if (module >= 0 && (phase < 2 || level < p.modules.at(module).unlock)) module = -1;
    input.training(p, phase, level, trust, potential, module >= 0 ? &p.modules.at(module) : nullptr);
}

void Panel::choose_skill(const Skill& s) {
    input.preset(s);
    if (catalog.ops.contains(selected)) {
        auto& refs = catalog.ops.at(selected).references;
        for (int i = 0; i < int(refs.size()); ++i)
            if (refs[i].skill.index == s.index && refs[i].skill.rank == s.rank) reference = i;
    }
    preset = "S" + std::to_string(s.index) + " " + s.name + "  Lv." + std::to_string(s.rank);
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
        grade = -1; floor = 0; auto_floor = true;
        triggers = {}; observed.reset(); kind = Kind::ordinary;
        choose_stage(-1);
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
    if (auto_floor && run.floor) floor = std::clamp(*run.floor, 1, 7);
    if (auto_grade && run.grade) grade = std::clamp(*run.grade, 0, 100);
    if (target && std::none_of(data.enemies.begin(), data.enemies.end(),
        [&](const auto& e) { return e.uid == target; })) target = 0;
    if (selected.empty()) {
        for (const auto& [id, op] : run.roster)
            if (id.starts_with("char_")) { selected = id; break; }
        if (selected.empty() && !data.units.empty()) selected = data.units.begin()->first;
    }
    auto owned = run.roster.find(selected);
    const auto* unit = owned == run.roster.end() ? nullptr : &owned->second;
    const bool has_training = unit && unit->level > 0;
    if (loaded == selected && (has_training ? observed && *observed == *unit : !observed)) return;
    observed.reset();
    if (unit && unit->level > 0) observed = *unit;
    edited = false;
    loaded = selected;
    reference = -1;
    preset.clear();
    input = {};
    if (catalog.ops.contains(selected)) {
        const auto& p = catalog.ops.at(selected);
        const auto* op = observed ? &*observed : nullptr;
        const Loadout load(catalog, p, op);
        phase = load.phase; level = load.level; trust = load.trust;
        potential = load.potential; module = load.module;
        input = load.input;
        if (!p.references.empty()) reference = int(p.references.size()) - 1;
        if (op) for (int i = 0; i < int(p.references.size()); ++i) {
            const auto& skill = p.references[i].skill;
            if (skill.index == op->skill_index && skill.rank == op->skill_rank) reference = i;
        }
        if (load.skill) choose_skill(*load.skill);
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
    conditions(run, triggers);
    const auto report = calculate(run, role, triggers);
    if (table("bonuses", {"属性与效果", "固定值", "百分比", "独立倍率"})) {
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
    ImGui::TextDisabled("局外加成先计入基础面板，局内加成与技能加攻相加。混合藏品可在多个分类中找到。");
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
    if (run.floor) {
        ImGui::SameLine(); ImGui::Checkbox("本局层数", &auto_floor);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(auto_floor && run.floor.has_value());
    ImGui::SetNextItemWidth(90);
    ImGui::InputInt("层数", &floor);
    ImGui::EndDisabled();
    floor = std::clamp(floor, 0, 7);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100);
    ImGui::DragFloat("额外生命倍率", &extra_hp, 1, 1, 5000, "%.1f%%", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    ImGui::Checkbox("列出备用敌人", &show_all);
    ImGui::TextDisabled("难度 -1 或层数 0 关闭相应修正。每层 +%d%%，计 %d 层。关卡生命包含地图与紧急词条。",
        floor_rate(s, grade), effective_floor(s, floor));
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
    if (auto id = compare_roster(catalog, data.run, triggers, selected); !id.empty()) {
        selected = id;
        loaded.clear();
        sync(data);
        op = find_op(data, selected);
    }
    conditions(data.run, triggers);
    const auto report = calculate(data.run, op ? op->role : Role{}, triggers);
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
        ImGui::SetNextItemWidth(80);
        changed |= ImGui::SliderInt("潜能", &potential, 1, 6, "%d", ImGuiSliderFlags_AlwaysClamp);
        auto label_for = [](const Module& m) { return m.name + "  Lv." + std::to_string(m.level); };
        ImGui::SetNextItemWidth(215);
        if (ImGui::BeginCombo("模组", module < 0 ? "无模组" : label_for(p.modules[module]).c_str())) {
            if (ImGui::Selectable("无模组", module < 0)) { module = -1; changed = true; }
            for (int i = 0; i < int(p.modules.size()); ++i) {
                const auto& m = p.modules[i];
                ImGui::BeginDisabled(phase < 2 || level < m.unlock);
                if (ImGui::Selectable(label_for(m).c_str(), module == i)) { module = i; changed = true; }
                ImGui::EndDisabled();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("读取本局练度")) { loaded.clear(); sync(data); }
        ImGui::SameLine();
        if (ImGui::Button("满级一潜试算")) {
            phase = p.phases.rbegin()->first;
            level = p.phases.at(phase).level;
            trust = 50; potential = 1; module = -1;
            for (int i = 0; i < int(p.modules.size()); ++i) {
                const auto& m = p.modules[i];
                if (m.level == 3 && (m.id == "uniequip_003_angel" || m.id == "uniequip_002_svrash")) module = i;
            }
            const int type = input.type;
            input = {}; input.type = type;
            preset.clear();
            if (!p.skills.empty()) choose_skill(p.skills.back());
            changed = true;
        }
        if (changed) {
            if (!preset.empty() && phase < 2 && (preset.starts_with("S3") ||
                (phase == 0 && preset.starts_with("S2")))) {
                const int type = input.type;
                input = {}; input.type = type; preset.clear();
            }
            load_profile(p);
            edited = true;
        }
        if (observed) {
            const auto& u = *observed;
            ImGui::TextDisabled("本局  精%d Lv.%d  潜%d  S%d Lv.%d   %s%s", u.phase, u.level, u.potential,
                u.skill_index, u.skill_rank, u.module.empty() ? "无已读模组" : u.module.c_str(),
                edited ? "    · 已调整试算" : "");
        } else ImGui::TextDisabled("库内试算默认满级、满信赖、一潜、无模组。");
        if (selected != "char_103_angel" && selected != "char_172_svrash")
            ImGui::TextWrapped("通用模型含等级、信赖、潜能和模组的固定属性。天赋、特殊攻击和模组机制请按下方参数设置。");
        if (input.basic_hits > 1) ImGui::TextDisabled("普攻每次 %d 段", input.basic_hits);
        if (input.arts_guard) ImGui::TextDisabled("术技卫士技能期按法术伤害计算。");
        if (input.no_basic)
            ImGui::TextColored(gold, "该分支常态不输出伤害，普攻 DPS 为 0。");
        if (reference >= 0 && reference < int(p.references.size())) {
            auto title = [](const Skill& s) {
                return "S" + std::to_string(s.index) + " " + s.name + " Lv." + std::to_string(s.rank);
            };
            if (ImGui::TreeNode("skill_reference", "技能说明与数值  ·  %s",
                                title(p.references[reference].skill).c_str())) {
                ImGui::SetNextItemWidth(235);
                if (ImGui::BeginCombo("查阅技能", title(p.references[reference].skill).c_str())) {
                    for (int i = 0; i < int(p.references.size()); ++i) {
                        const auto& s = p.references[i].skill;
                        auto caption = title(s);
                        if (observed && s.index >= 1 && s.index <= 3 &&
                            (observed->ranks[s.index - 1] == s.rank ||
                            (observed->skill_index == s.index && observed->skill_rank == s.rank)))
                            caption += " · 本局";
                        if (ImGui::Selectable(caption.c_str(), reference == i)) reference = i;
                    }
                    ImGui::EndCombo();
                }
                const auto& ref = p.references[reference];
                const auto& s = ref.skill;
                ImGui::TextWrapped("%s", ref.description.c_str());
                ImGui::TextDisabled("初始 %.0f / 所需 %.0f 技力    %s", s.initial, s.cost,
                    ref.recovery == 1 ? "自动回复" : ref.recovery == 2 ? "攻击回复" :
                    ref.recovery == 4 ? "受击回复" : "特殊回复");
                auto exact = std::find_if(p.skills.begin(), p.skills.end(), [&](const Skill& k) {
                    return k.index == s.index && k.rank == s.rank;
                });
                if (exact != p.skills.end()) {
                    if (ImGui::Button("套用技能预设")) choose_skill(*exact);
                } else {
                    if (ImGui::Button("带入攻击参数供调整")) {
                        input.preset(s);
                        input.automatic = ref.recovery == 1;
                        if (!input.automatic) input.cooldown = 0;
                        if (s.duration <= 0) input.duration = 30;
                        preset = "自定义 · " + title(s);
                    }
                    ImGui::TextWrapped("仅带入直接的攻击、攻速、间隔、单段倍率和段数。请核对多阶段或单次技能的出手次数，非自动回复请填写实际空窗。");
                }
                ImGui::TreePop();
            }
        }
    }
    if (op && op->deployed && op->interval > 0) {
        if (ImGui::Button("取一次场上面板")) {
            const auto type = input.type;
            input = {}; input.type = type;
            edited = true;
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
    ImGui::Checkbox("套用藏品属性", &input.apply_stats);
    ImGui::SameLine(); ImGui::Checkbox("套用伤害乘区", &input.apply_damage);
    if (input.angel_x || input.angel_y) {
        ImGui::SameLine(); ImGui::Checkbox("空中目标", &input.air);
    }
    if (input.lord) { ImGui::SameLine(); ImGui::Checkbox("远程普攻", &input.distant); }
    if (input.per_stack > 0) {
        ImGui::SetNextItemWidth(140);
        ImGui::SliderInt("穿透层数", &input.stacks, 0, 25, "%d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SameLine(); ImGui::TextDisabled("固定穿透 %.0f", input.per_stack * input.stacks);
    }
    if (ImGui::TreeNode("补充属性和穿透")) {
        field("局内攻击 %", input.field_atk, -100, 5000);
        ImGui::SameLine(); field("局内攻速", input.field_speed, -600, 600);
        field("无视防御", input.pierce, 0, 100000);
        ImGui::SameLine(); field("无视法抗", input.ignore_mr, 0, 100);
        ImGui::TreePop();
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
    if (input.no_basic) {
        bool enabled = !input.no_skill;
        if (ImGui::Checkbox("技能造成伤害", &enabled)) input.no_skill = !enabled;
        ImGui::SetNextItemWidth(115);
    }
    ImGui::Combo("伤害类型", &input.type, "物理\0法术\0真实\0");
    if (catalog.ops.contains(selected) && !catalog.ops.at(selected).skills.empty()) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(235);
        if (ImGui::BeginCombo("载入预设", preset.empty() ? "选择技能和等级" : preset.c_str())) {
            for (auto& skill : catalog.ops.at(selected).skills) {
                auto label = "S" + std::to_string(skill.index) + " " + skill.name + "  Lv." + std::to_string(skill.rank);
                bool current = label == preset;
                if (observed && skill.index >= 1 && skill.index <= 3 &&
                    (observed->ranks[skill.index-1] == skill.rank ||
                    (observed->skill_index == skill.index && observed->skill_rank == skill.rank)))
                    label += " · 本局";
                if (ImGui::Selectable(label.c_str(), current)) choose_skill(skill);
            }
            ImGui::EndCombo();
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("清空技能修正")) {
        input.skill_atk = input.skill_speed = input.skill_time = 0;
        input.power = input.damage = 100;
        input.hits = input.basic_hits;
        input.automatic = input.silver_skill = input.indefinite = false;
        input.initial = 0; input.first_frame = -1;
        preset.clear();
    }
    if (preset.empty()) ImGui::TextDisabled("自定义技能 · 请按技能说明核对下方参数。");
    if (input.indefinite) ImGui::TextDisabled("持续时间无限或由生存决定，默认试算 30 秒，循环不计空窗。");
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
    ImGui::SameLine(); field(input.automatic ? "所需技力" : "空窗 (秒)", input.cooldown, 0, 3600);
    ImGui::SameLine(); ImGui::Checkbox("自动回复", &input.automatic);
    if (input.automatic) field("初始技力", input.initial, 0, 1000);
    if (input.automatic) ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    ImGui::InputInt("首次命中帧 (-1 自动)", &input.first_frame);
    input.first_frame = std::clamp(input.first_frame, -1, 108000);
    const auto normal = solve(input, e, report, false);
    const auto skill = solve(input, e, report, true);
    if (normal.interval <= 0 || skill.interval <= 0 || input.atk <= 0) {
        ImGui::TextColored(gold, "请设置正的面板攻击与有效攻击间隔。");
        return;
    }
    const auto base = solve(input, {}, report, false);
    const auto ref = window(input, {}, report);
    const auto actual = window(input, e, report);
    ImGui::SeparatorText("单体理论输出");
    ImGui::TextColored(teal, "0 甲 0 抗    普攻 %.2f DPS    技能期 %.2f DPS    总伤 %.1f    循环 %.2f DPS",
                       base.dps, ref.dps, ref.total, ref.cycle_dps);
    if (table("theory", {"当前目标", "攻击力", "攻速", "间隔帧", "主伤每段", "附伤", "每次总伤", "持续 DPS"})) {
        auto line = [&](const char* name, const Output& out) {
            cell("%s", name); cell("%.1f", out.atk); cell("%.1f", out.speed);
            cell("%d", out.frames); cell("%.2f", out.per_hit); cell("%.2f", out.extra); cell("%.2f", out.volley);
            ImGui::TableNextColumn();
            ImGui::TextColored(teal, "%.2f", out.dps);
        };
        line("普攻", normal);
        line("技能", skill);
        ImGui::EndTable();
    }
    ImGui::TextColored(teal, "当前目标   %d 次攻击   技能期 %.2f DPS   总伤 %.1f   循环 %.2f DPS",
                       actual.count, actual.dps, actual.total, actual.cycle_dps);
    if (input.automatic) ImGui::Text("首次等待 %.2f 秒    回转 %.2f 秒", actual.delay, actual.off);
    if (e.hp > 0)
        ImGui::Text("一轮技能后剩余生命约 %.0f", std::max(0., e.hp - actual.total));
    ImGui::TextWrapped("按 30 帧/秒，首击默认取攻击间隔中点附近，本次为第 %d 帧。技能期按命中次数计伤，循环含空窗普攻。持续 DPS 不含首击增伤和短时加攻。", actual.first);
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
