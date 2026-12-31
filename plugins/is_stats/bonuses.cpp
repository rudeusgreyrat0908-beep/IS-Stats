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
    {"enemy_lighter", "敌人重量"}, {"damage_scale[caster]", "术师法术伤害"},
    {"field.atk", "局内攻击"}, {"field.max_hp", "局内生命"}, {"field.def", "局内防御"},
    {"field.attack_speed", "局内攻速"}, {"heal_scale", "治疗倍率"},
    {"level_max_cost_add", "费用上限"}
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
State apply(const Run& run, const Role& role, const Source& src, const Effect& e, BonusReport& out, const Conditions& env) {
    if (classify(e) == Group::explore) return State::exploration;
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
        if (key == "key" && (e.key.starts_with("global_buff_") || e.key == "char_ability_new")) continue;
        if (key == "tile" && tag(e,"key") == "atk_up_locate_on_begin_tile") continue;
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
    auto val = [&](const char* name, double fallback = 0.) {
        auto it = e.numbers.find(name);
        return it == e.numbers.end() ? fallback : it->second;
    };
    if (k == "global_buff_normal" || k == "char_ability_new") {
        const auto name = tag(e, "key");
        if (name == "atk_up_on_skill_start" || name == "rogue_5_atk_up_when_skill_start[global]") {
            if (name != "atk_up_on_skill_start" && !env.special_tile) return State::triggered;
            if (val("duration") <= 0) return State::conditional;
            out.opening.push_back({val("atk"), val("duration")});
            return State::timed;
        }
        if (name == "atk_up_on_skill_start[stacked]") {
            const double cap = std::max(0., val("max_stack_cnt"));
            out.stacked_atk += val("atk") * std::min<double>(std::max(1, env.uses), cap);
            out.previous_atk += val("atk") * std::min<double>(std::max(0, env.uses - 1), cap);
            return State::timed;
        }
        if (name == "rogue_6_enemy_hp_savage" && val("max_hp") > 0) {
            out.resident_hp *= val("max_hp");
            return State::timed;
        }
        if (name == "rogue_6_char_first_damage" && val("damage_scale") > 0) {
            if (!env.fresh_enemy) return State::triggered;
            out.first_damage *= val("damage_scale");
            return State::timed;
        }
        if (name == "damage_scale[caster]") {
            if (role.profession != "caster") return State::mismatch;
            out.attributes[name].scale *= val("damage_scale", 1);
            return State::counted;
        }
        if (name == "heal_scale") {
            out.attributes[name].scale *= val("heal_scale", 1);
            return State::counted;
        }
        const bool inventory = name == "rogue_6_relic_inventory";
        if (inventory || name == "rogue_6_relic_inventory_value" || name == "rogue_6_relic_inventory_cost") {
            const int count = run.scrap.value_or(env.scrap);
            const int unused = run.scrap_limit ? *run.scrap_limit - count : env.free_slots;
            if (name == "rogue_6_relic_inventory_cost") {
                if (unused < val("cnt")) return State::triggered;
                out.attributes["cost"].flat += val("value");
                return State::counted;
            }
            const double stacks = inventory ? count : std::min(val("cnt_max", 50),
                std::floor(run.scrap_value.value_or(env.value) / std::max(1., val("value", 5))));
            if (stacks <= 0) return State::triggered;
            for (auto attr : {"max_hp", "atk", "def"})
                if (val(attr)) out.attributes[std::string("field.") + attr].percent += stacks * val(attr);
            return State::counted;
        }
        const std::map<std::string, bool> enabled{
            {"atk_up_locate_on_begin_tile", env.on_spawn}, {"first_deploy_char_attri_up", env.first_deploy},
            {"rogue_2_attr_up[evade]", env.evaded}, {"rogue_5_attr_up[evade]", env.evaded},
            {"rogue_3_atk_speed_boost[when_take_dmg]", env.took_hit},
            {"rogue_5_character_in_candle_holder_common_buff", env.candle},
            {"atkup[blockjustone]", env.blocked == 1}, {"atkanddefup[blocktwoormore]", env.blocked >= 2},
            {"atkspeedupandevade[blockthreeormore]", env.blocked >= 3}};
        if (enabled.contains(name)) {
            if (!enabled.at(name)) return State::triggered;
            for (auto attr : {"atk", "max_hp", "def"})
                if (val(attr)) out.attributes[std::string("field.") + attr].percent += val(attr);
            if (val("attack_speed")) out.attributes["field.attack_speed"].flat += val("attack_speed");
            if (val("one_minus_status_resistance"))
                out.attributes["one_minus_status_resistance"].percent += val("one_minus_status_resistance");
            return State::counted;
        }
    }
    if (values.size() != 1) return State::conditional;
    const auto& [field, v] = values.front();
    const auto key = tag(e, "key");
    if ((k == "level_init_cost_add" || k == "level_char_limit_add" ||
         k == "level_life_point_add" || k == "level_max_cost_add") && field == "value") {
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

Group classify(const Effect& e) {
    const auto& k = e.key;
    const auto sub = tag(e, "key");
    auto has = [&](const char* part) { return k.find(part) != std::string::npos; };
    if (has("reward") || has("recruit") || has("shop_") || has("upgrade") ||
        has("choice") || has("copper_exchange") || has("extra_drop") || has("into_") ||
        has("map_") || has("node_") || has("zone_") || has("dice") || has("stash") ||
        has("immediate_") || has("change_stage") || has("treasure") || has("enroll") ||
        has("dynamic_param") || k == "level_life_point_add" || has("life_point_modify") ||
        has("layer_pass") || sub.find("relic_mark") != std::string::npos) return Group::explore;
    if (sub.starts_with("enemy_damage_scale[") || has("final_scaler") ||
        e.numbers.contains("damage_scale") || e.numbers.contains("atk_scale")) return Group::multiplier;
    if (k.starts_with("enemy_") || sub.starts_with("enemy_") || sub == "rogue_6_enemy_hp_savage")
        return Group::enemy;
    if (e.numbers.contains("attack_speed") || e.numbers.contains("base_attack_time"))
        return Group::speed;
    if (has("skill_cost") || sub.starts_with("modify_sp") || e.numbers.contains("sp_recovery_per_sec"))
        return Group::skills;
    if (e.numbers.contains("cost") || sub.ends_with("_cost") || has("cost") || has("char_limit") || has("token_card") ||
        e.numbers.contains("respawn_time") || e.numbers.contains("max_deploy_count")) return Group::deploy;
    if (has("char_attribute") || has("squad_attribute") || has("random_target_attribute"))
        return Group::panel;
    if (e.numbers.contains("atk") || e.numbers.contains("def") || e.numbers.contains("max_hp") ||
        e.numbers.contains("block_cnt")) return Group::field;
    return Group::mechanism;
}

const char* group_name(Group g) {
    static constexpr const char* labels[] = {"全部藏品", "战斗 · 全部", "局外面板", "局内属性",
        "倍率与易伤", "攻速与间隔", "技力与回转", "敌方属性", "费用与部署", "战斗机制", "探索与资源"};
    return labels[static_cast<int>(g)];
}

bool belongs(const Source& src, Group group) {
    if (group == Group::all) return true;
    if (src.effects.empty()) return group == Group::explore;
    for (const auto& effect : src.effects) {
        const auto tag = classify(effect);
        if (tag == group || (group == Group::combat && tag != Group::explore)) return true;
    }
    return false;
}

const char* reason(const Effect& e) {
    const auto name = e.key + " " + tag(e, "key");
    auto has = [&](const char* key) { return name.find(key) != std::string::npos; };
    if (has("random_target")) return "随机选中时生效";
    if (has("skill_start") || has("on_skill")) return "技能开启时触发";
    if (has("first_damage")) return "仅首次命中";
    if (has("enemy_hp_savage")) return "仅居民作战";
    if (has("inventory")) return "按零件箱数量、空位或估值";
    if (has("evade")) return "闪避后生效";
    if (has("candle_holder")) return "伺烛客专属";
    if (has("block")) return "依赖当前阻挡数";
    if (has("squad")) return "依赖出战编队";
    if (e.numbers.contains("prob")) return "概率触发";
    if (e.numbers.contains("duration")) return "仅在效果持续期间生效";
    if (e.strings.contains("stack_by_res")) return "随持有资源叠层";
    return "按藏品说明触发，常驻属性不含此效果";
}

BonusReport calculate(const Run& run, const Role& role, const Conditions& triggers) {
    BonusReport report;
    for (const Source& source : run.sources) {
        auto& row = report.states.emplace_back();
        for (const auto& effect : source.effects) {
            const auto state = apply(run, role, source, effect, report, triggers);
            row.push_back(state);
        }
    }
    return report;
}

} // namespace ark::is_stats
