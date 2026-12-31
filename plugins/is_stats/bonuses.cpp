#include "model.h"

#include <cctype>

namespace ark::is_stats {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

namespace {

using Labels = std::map<std::string, const char*>;
const Labels stats{
    {"max_hp", "生命上限"}, {"atk", "攻击"}, {"def", "防御"}, {"magic_resistance", "法抗"},
    {"attack_speed", "攻击速度"}, {"base_attack_time", "基础攻击间隔"}, {"cost", "部署费用"},
    {"block_cnt", "阻挡数"}, {"respawn_time", "再部署时间"}, {"max_deploy_count", "部署次数"},
    {"hp_recovery_per_sec", "每秒回复生命"}, {"base_force_level", "推拉力度"},
    {"hp_recovery_per_sec_by_max_hp_ratio", "每秒回复生命比例"}, {"def_penetrate", "防御穿透"},
    {"one_minus_status_resistance", "异常持续时间系数"}, {"sp_recovery_per_sec", "每秒技力回复"},
    {"def_penetrate_fixed", "固定防御穿透"}, {"magic_resist_penetrate", "法抗穿透"},
    {"magic_resist_penetrate_fixed", "固定法抗穿透"}, {"mass_level", "重量"},
    {"move_speed", "移动速度"}
};

const Labels other{
    {"level_char_limit_add", "可部署人数"}, {"level_init_cost_add", "初始费用"},
    {"level_life_point_add", "目标生命"}, {"level_cost_increase_time_mul", "回费间隔"},
    {"char_skill_cost_mul", "技能所需技力"}, {"modify_sp[born]", "部署时技力"},
    {"modify_sp[pioneer]", "先锋初始技力"}, {"modify_sp_recover[normal]", "自动回复技力/秒"},
    {"enemy_damage_scale[phy]", "敌人受到物理伤害"}, {"enemy_damage_scale[mag]", "敌人受到法术伤害"},
    {"enemy_damage_scale[pure]", "敌人受到真实伤害"}, {"enemy_max_hp_down", "敌人生命上限"},
    {"enemy_atk_down", "敌人攻击"}, {"enemy_def_down", "敌人防御"},
    {"enemy_move_speed_down", "敌人移动速度"}, {"enemy_attack_speed_down", "敌人攻速"},
    {"enemy_lighter", "敌人重量"}
};

std::string tag(const Effect& e, const char* key) {
    auto it = e.strings.find(key);
    return it == e.strings.end() ? "" : lower(it->second);
}

bool matches(const std::string& mask, const std::string& value) {
    if (mask.empty()) return true;
    if (value.empty()) return false;
    return ("|" + mask + "|").find("|" + lower(value) + "|") != std::string::npos;
}

std::optional<int> layers(const Run& run, const Source& source, const Effect& e) {
    if (e.active_layer) return e.active_layer;
    if (!e.strings.contains("stack_by_res")) return source.layer;
    auto resource = tag(e, "stack_by_res");
    std::optional<int> amount;
    if (resource.ends_with("_gold")) amount = run.gold;
    if (resource.ends_with("_scrap")) amount = run.scrap;
    if (resource.ends_with("_population")) amount = run.hope;
    if (!amount || *amount < 0) return {};
    auto it = e.numbers.find("stack_by_res_cnt");
    const double step = it == e.numbers.end() ? 1 : it->second;
    if (step > 1e9 || std::trunc(step) != step) return {};
    return *amount / static_cast<int>(std::max(1., step));
}

// Accept a complete, understood blackboard or keep the entire effect as a detail.
// A new selector, trigger, validator or condition must not silently become a team buff.
State apply(const Run& run, const Role& role, const Source& src, const Effect& e, BonusReport& out) {
    if (e.inactive) return State::inactive;
    if (!matches(tag(e, "selector.profession"), role.profession) ||
        !matches(tag(e, "selector.buildable"), role.position)) return State::mismatch;
    const bool by_layer = e.key.starts_with("layer_") || e.key == "level_init_cost_add_by_layer";
    for (const auto& [key, val] : e.strings) {
        if (key == "selector.profession" || key == "selector.buildable") continue;
        if (key == "selector.char" || key == "selector.sub_profession") {
            const auto& match = key == "selector.char" ? role.id : role.branch;
            if (match.empty()) return State::conditional;
            if (!matches(lower(val), match)) return State::mismatch;
            continue;
        }
        if (key == "stack_by_res" && by_layer) continue;
        if (key == "key" && e.key.starts_with("global_buff_")) continue;
        return State::conditional;
    }
    const auto n = by_layer ? layers(run, src, e) : std::optional<int>(1);
    if (!n || *n < 0) return State::conditional;
    if (!*n) return State::inactive;
    auto k = by_layer && e.key.starts_with("layer_") ? e.key.substr(6) : e.key;
    if (k == "level_init_cost_add_by_layer") k = "level_init_cost_add";
    std::vector<std::pair<std::string, double>> values;
    for (const auto& [key, value] : e.numbers) {
        if (!std::isfinite(value)) return State::conditional;
        if (key == "stack_by_res_cnt" && by_layer && e.strings.contains("stack_by_res")) continue;
        values.emplace_back(key, value);
    }
    if (values.empty()) return State::conditional;
    if (k == "char_attribute_add" || k == "char_attribute_mul" ||
        k == "char_attribute_final_scaler" || k == "enemy_attribute_add" ||
        k == "enemy_attribute_mul") {
        for (const auto& [attr, value] : values)
            if (!stats.contains(attr)) return State::conditional;
        if (k.ends_with("_scaler") && by_layer) return State::conditional;
        for (const auto& [attr, value] : values) {
            auto& a = out.attributes[k.starts_with("enemy_") ? "enemy." + attr : attr];
            if (k.ends_with("_add")) a.flat += value * *n;
            if (k.ends_with("_mul")) a.percent += value * *n;
            if (k.ends_with("_scaler")) a.scale *= value < 0 ? 1 + value : value;
        }
        return State::counted;
    }
    if (values.size() != 1) return State::conditional;
    const auto& [field, v] = values.front();
    const auto key = tag(e, "key");
    if ((k == "level_init_cost_add" || k == "level_char_limit_add" ||
         k == "level_life_point_add") && field == "value") {
        out.attributes[k].flat += *n * v;
    } else if ((k == "level_cost_increase_time_mul" || k == "char_skill_cost_mul") &&
               field == "scale") {
        out.attributes[k].scale *= v;
    } else if (k == "global_buff_stack_base_one" && key.starts_with("enemy_damage_scale[") &&
               other.contains(key) && field == "damage_scale") {
        out.attributes[key].scale += v - 1;
    } else if (k == "global_buff_stack" &&
               (((key == "modify_sp[born]" || key == "modify_sp[pioneer]") && field == "sp") ||
                (key == "modify_sp_recover[normal]" && field == "sp_recovery_per_sec"))) {
        out.attributes[key].flat += v;
    } else if (k == "global_buff_normal" && key == "enemy_lighter" && field == "mass_level") {
        out.attributes[key].flat += v;
    } else if (k == "global_buff_normal" && key == "enemy_" + field + "_down" &&
               other.contains(key)) {
        if (field == "attack_speed") out.attributes[key].flat += v;
        else out.attributes[key].percent += v;
    } else {
        return State::conditional;
    }
    return State::counted;
}

} // namespace

const char* attr_name(const std::string& key) {
    if (stats.contains(key)) return stats.at(key);
    if (other.contains(key)) return other.at(key);
    return key.c_str();
}

const char* reason(const Effect& e) {
    const std::string name = e.key + " " + tag(e, "key");
    auto has = [&](const char* key) { return name.find(key) != std::string::npos; };
    if (has("random_target")) return "随机目标，无法确定是否选中该干员";
    if (e.numbers.contains("prob") || has("_prob")) return "概率效果，不能当作常驻加成";
    if (has("skill_start") || has("on_skill")) return "技能触发，未按常驻加成计算";
    if (e.numbers.contains("duration")) return "限时生效，未计算覆盖时间";
    if (has("condition") || has("validator")) return "尚不能确认触发条件";
    if (has("reward") || has("recruit") || has("shop_") || has("node_") || has("map_"))
        return "探索、招募或奖励效果，不折算为常驻属性";
    if (has("squad")) return "依赖队伍构成，未核对全部条件";
    if (e.strings.contains("stack_by_res") && !e.active_layer)
        return "资源数量或叠层规则未确认";
    if (e.strings.contains("selector.char") || e.strings.contains("selector.sub_profession"))
        return "干员、分支或附加条件未确认";
    if (has("ability") || has("global_buff")) return "特殊能力，暂未实现该效果的计算";
    if (e.key.empty()) return "未读到效果配置";
    return "暂未支持这组参数，保留原始说明";
}

BonusReport calculate(const Run& run, const Role& role) {
    BonusReport report;
    for (const Source& source : run.sources) {
        auto& row = report.states.emplace_back();
        for (const auto& effect : source.effects) {
            const auto state = apply(run, role, source, effect, report);
            row.push_back(state);
            if (state == State::conditional) ++report.pending;
        }
    }
    return report;
}

} // namespace ark::is_stats
