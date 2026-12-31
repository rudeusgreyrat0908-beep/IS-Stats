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

void ratio(double n, double d) {
    if (d > 0) cell("%.2f", n / d);
    else cell("%s", "--");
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
    if (source.owned) title += "    层数 " + std::to_string(source.layer);
    if (counted) title += "    已计 " + std::to_string(counted);
    if (pending) title += "    待判断 " + std::to_string(pending);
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
        ImGui::TextWrapped("%s", parameters(source.effects[i]).c_str());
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

void Panel::draw(const Snapshot& data, DamageLog& log, bool replay) {
    const auto& run = data.run;
    const auto& stats = log.stats;
    if (replay) ImGui::TextColored(gold, "测试宿主  /  模拟回放");
    const auto owned = std::count_if(run.sources.begin(), run.sources.end(),
                                     [](const Source& s) { return s.owned; });
    if (!run.topic.empty()) {
        ImGui::TextColored(teal, "%s    %s    藏品及分队 %d", run.topic.c_str(),
                           run.in_battle ? "本场输入" : "背包预估", static_cast<int>(owned));
        if (run.gold) { ImGui::SameLine(); ImGui::Text("  源石锭 %d", *run.gold); }
        if (run.hope) { ImGui::SameLine(); ImGui::Text("  希望 %d", *run.hope); }
    }
    if (stats.battle) {
        ImGui::Text("%s  %.2f s    %s", stats.ended ? "上一场" : "统计中", stats.game_time,
                    stats.stage.c_str());
        if (stats.partial) ImGui::TextColored(gold, "记录不完整，DPS 从已记录片段起点计算");
    }
    if (!data.error.empty()) ImGui::TextWrapped("读取提示  %s", data.error.c_str());

    std::set<std::string> ids;
    for (const auto& [id, op] : data.units) ids.insert(id);
    for (const auto& [id, op] : run.roster) ids.insert(id);
    for (const auto& [id, row] : stats.rows) ids.insert(id);
    if (!ids.contains(selected)) {
        selected.clear();
        if (!ids.empty()) {
            selected = *ids.begin();
            for (const auto& id : ids)
                if (id.starts_with("char_")) { selected = id; break; }
        }
    }
    if (!ids.empty()) {
        ImGui::SetNextItemWidth(-95);
        if (ImGui::BeginCombo("选择干员", describe(data, selected).c_str())) {
            for (const auto& id : ids) {
                if (ImGui::Selectable(describe(data, id).c_str(), selected == id)) selected = id;
                if (selected == id) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
    }
    const auto* op = find_op(data, selected);
    if (ImGui::BeginTabBar("analysis")) {
        if (ImGui::BeginTabItem("藏品与加成")) {
            bonuses(run, op);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("干员 DPS")) {
            damage(data, log, op);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("敌人血量")) {
            enemies(data);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void Panel::bonuses(const Run& run, const Operator* op) {
    if (run.topic.empty()) {
        ImGui::TextWrapped("等待集成战略背包或战斗数据。进入战斗后，可在另两个页面查看伤害和敌人血量。");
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
    ImGui::TextDisabled("属性按 (基础 + 固定值) × (1 + 百分比) × 独立倍率估算。实际面板见干员页。");
    ImGui::Separator();
    ImGui::SetNextItemWidth(225);
    ImGui::InputTextWithHint("##find", "搜索藏品名称或 ID", relic_search, sizeof(relic_search));
    ImGui::SameLine();
    ImGui::Checkbox("只看待判断", &pending_only);
    ImGui::SameLine();
    ImGui::TextColored(gold, "%d 条条件或特殊效果未折算", report.pending);
    const auto query = lower(relic_search);
    for (size_t i = 0; i < run.sources.size(); ++i) {
        const auto& src = run.sources[i];
        if (!query.empty() && lower(src.name + src.id).find(query) == std::string::npos) continue;
        ImGui::PushID(static_cast<int>(i));
        detail(src, report.states[i], pending_only);
        ImGui::PopID();
    }
}

void Panel::damage(const Snapshot& data, DamageLog& log, const Operator* op) {
    auto& stats = log.stats;
    if (!stats.battle) {
        ImGui::TextDisabled("等待第一场战斗。");
        return;
    }
    const auto row = stats.rows.find(selected);
    const damage_meter::ActorRow empty{};
    const auto& a = row == stats.rows.end() ? empty : row->second;
    const Detail zero;
    const auto& d = log.details.contains(selected) ? log.details.at(selected) : zero;
    const double sec = stats.duration();
    if (sec > 0) {
        ImGui::TextColored(teal, "实际 DPS  %.2f     计算 DPS  %.2f     近 5 秒  %.2f     近 10 秒  %.2f",
                           a.actual / sec, a.calculated / sec, d.last_dps(stats.game_time, sec, 5),
                           d.last_dps(stats.game_time, sec, 10));
    }
    const auto total = stats.total(true);
    ImGui::Text("累计扣血 %.2f    计算伤害 %.2f    占比 %.1f%%    计时 %.2f s",
                a.actual, a.calculated, total > 0 ? 100 * a.actual / total : 0, sec);
    if (table("types", {"类型", "次数", "扣血", "计算", "实际 DPS", "均次扣血", "最高扣血"})) {
        for (size_t i = 0; i < a.types.size(); ++i) {
            cell("%s", damage_meter::kDamageTypeNames[i]);
            cell("%llu", static_cast<unsigned long long>(d.counts[i]));
            cell("%.1f", a.types[i].actual);
            cell("%.1f", a.types[i].calculated);
            ratio(a.types[i].actual, sec);
            ratio(a.types[i].actual, static_cast<double>(d.counts[i]));
            cell("%.1f", d.maximum[i]);
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("按战斗时间和来源 ID 统计。元素损伤累积 %.1f，单独记录。", a.elemental_buildup);
    if (!stats.ended) {
        if (ImGui::Button(log.measuring ? "结束计时" : "开始分段计时")) {
            if (log.measuring) log.measuring = false;
            else log.begin_segment();
        }
        if (log.marked) ImGui::SameLine();
    }
    if (log.marked) {
        const auto& s = log.segment;
        const auto damage = s.rows.contains(selected) ? s.rows.at(selected).actual : 0.;
        ImGui::Text("区间 %.2f s    扣血 %.1f    DPS %.2f", s.duration(), damage,
                    s.duration() ? damage / s.duration() : 0);
    }
    if (op && op->deployed) {
        ImGui::Separator();
        live_stats(*op);
        if (ImGui::CollapsingHeader("对选中敌人的单体 DPS 估算")) {
            auto it = std::find_if(data.enemies.begin(), data.enemies.end(),
                                   [&](auto& e) { return e.uid == target && (hidden || !e.hidden); });
            if (it == data.enemies.end()) {
                ImGui::TextDisabled("请先在敌人血量页点选一名在场敌人。");
            } else if (op->interval > 0) {
                ImGui::Text("%s  #%u    防御 %.1f    法抗 %.1f", it->name.c_str(), it->uid, it->def, it->mr);
                ImGui::SetNextItemWidth(110);
                ImGui::Combo("##damage", &damage_type, "物理\0法术\0真实\0");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(125);
                ImGui::DragFloat("攻击倍率", &multiplier, 1, 0, 5000, "%.1f%%", ImGuiSliderFlags_AlwaysClamp);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(75);
                ImGui::DragInt("段数", &hits, .1f, 1, 100, "%d", ImGuiSliderFlags_AlwaysClamp);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(100);
                ImGui::DragFloat("伤害倍率", &damage_scale, 1, 0, 5000, "%.1f%%", ImGuiSliderFlags_AlwaysClamp);
                auto est = estimate(op->current[1], op->interval, *it, damage_type, multiplier / 100.,
                                    hits, damage_scale / 100.);
                ImGui::TextColored(teal, "每段 %.2f    单体 DPS %.2f", est.per_hit, est.dps);
                ImGui::TextWrapped("使用当前攻击和间隔。倍率、段数需手动设定，未模拟穿透、闪避、屏障或技能循环。");
            }
        }
    }
    if (ImGui::CollapsingHeader("最近 10 秒伤害明细") &&
        table("last", {"时间", "类型", "实际扣血", "计算伤害"})) {
        for (auto it = d.recent.rbegin(); it != d.recent.rend(); ++it) {
            if (it->time <= stats.game_time - 10) break;
            cell("%.3f", it->time);
            cell("%s", damage_meter::kDamageTypeNames[it->type]);
            cell("%.2f", it->actual);
            cell("%.2f", it->calculated);
        }
        ImGui::EndTable();
    }
}

void Panel::enemies(const Snapshot& data) {
    ImGui::SetNextItemWidth(235);
    ImGui::InputTextWithHint("##enemy", "名称、ID 或实例编号", enemy_search, sizeof(enemy_search));
    ImGui::SameLine();
    ImGui::Checkbox("包含隐藏或暂离场单位", &hidden);
    ImGui::TextDisabled("点选一行，再到干员 DPS 页展开单体估算。血量不含额外屏障。");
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
            target = e->uid;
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
