#include "model.h"

#include <cctype>
#include <string_view>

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
    {"level_max_cost_add", "费用上限"}, {"damage.out", "我方造成伤害"},
    {"power.out", "我方攻击倍率"}, {"damage.block", "对阻挡目标物法增伤"},
    {"enemy.ep", "敌人元素损伤"}, {"enemy.element", "敌人元素易伤"},
    {"enemy.incoming", "敌人全伤害易伤"}, {"field.speed_idle", "非技能攻速"},
    {"field.magic_resistance", "局内法抗"}, {"field.block_cnt", "局内阻挡数"}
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
    const auto sub = tag(e, "key");
    const auto rank_tag = tag(e, "selector.enemy_level_type");
    const int rank = rank_tag == "elite" ? 1 : rank_tag == "boss" ? 2 : 0;
    const bool aura = sub == "rogue_3_relic_book_4" || sub == "rogue_3_relic_book_6";
    if ((!aura && !matches(tag(e, "selector.profession"), role.profession)) ||
        !matches(tag(e, "selector.buildable"), role.position)) return State::mismatch;
    const bool sky = run.focus.starts_with("ro5_sv_") || lower(run.level_id).find("rogue5_sv-") != std::string::npos;
    const bool boss = run.focus.starts_with("ro5_b_") || lower(run.level_id).find("rogue5_b-") != std::string::npos;
    const bool random = e.key == "layer_char_random_target_attribute";
    const bool by_layer = e.key.starts_with("layer_") || e.key == "level_init_cost_add_by_layer";
    for (const auto& [key, val] : e.strings) {
        if (key == "trig_type" && lower(val) == "take_out" && outside_kind(src.id) == "通宝") continue;
        if (src.id.starts_with("rogue_5_copper_buff_") && sub.starts_with("enemy_")) {
            if (key == "validator.roguelike_event_type" && lower(val) == "battle_boss") {
                if (!boss) return State::inactive;
                continue;
            }
            if (key == "validator.roguelike_sky_zone_event_type" &&
                (lower(val) == "battle" || lower(val) == "battle_hard")) {
                // The two sky validators carry identical modifiers in the copper table.
                // On the map use one copy. In combat use the instantiated handler.
                if (!sky || (!e.active_layer && lower(val) != "battle")) return State::inactive;
                continue;
            }
        }
        if (key == "selector.profession" || key == "selector.buildable") continue;
        if (key == "selector.enemy_level_type" && rank && sub.starts_with("enemy_") && sub.ends_with("_down")) continue;
        if (key == "selector.char" || key == "selector.sub_profession") {
            const auto& match = key == "selector.char" ? role.id : role.branch;
            if (match.empty()) return State::conditional;
            if (!matches(lower(val), match)) return State::mismatch;
            continue;
        }
        if (key == "stack_by_res" && by_layer) continue;
        if (key == "key" && (e.key.starts_with("global_buff_") || e.key == "char_ability_new")) continue;
        if (key == "tile" && (sub == "atk_up_locate_on_begin_tile" || sub == "rogue_4_finaldefense[end_tile]")) continue;
        if (key == "tag" && (sub == "damage_scale[filter_tag]" || sub == "atk_scale[filter_tag]" ||
            sub == "rogue_4_damage_scale[tag]")) continue;
        if (key == "node" && sub == "rogue_5_character_in_candle_holder_common_buff") continue;
        if (random && key == "effect") continue;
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
    auto enabled = [&](const char* hint, bool fallback = false) {
        auto it = env.enabled.find(src.id);
        bool on = it != env.enabled.end() ? it->second : fallback;
        if (!src.id.empty()) out.switches.try_emplace(src.id, BonusReport::Switch{hint, on});
        return on;
    };
    auto stacks = [&](double maximum, int initial = 1) {
        const int cap = int(std::clamp(maximum, 1., 999.));
        if (cap > 1) out.stack_caps[src.id] = cap;
        const auto it = env.stacks.find(src.id);
        return std::clamp(it == env.stacks.end() ? initial : it->second, 1, cap);
    };
    if (k == "char_squad_attribute_mul" || k == "char_squad_attribute_add" || k == "char_squad_attribute_mul_ex") {
        bool distinct = k.ends_with("_ex");
        if (!enabled(distinct ? "出战职业数" : "出战编队中符合条件的人数")) return State::triggered;
        int count = stacks(distinct ? 8 : 16);
        for (auto& [attr, value] : values) {
            if (!stats.contains(attr)) continue;
            if (k.ends_with("_add")) out.attributes[attr].flat += value * count;
            else out.attributes[attr].percent += value * count;
        }
        return State::counted;
    }
    if (random) {
        if (!enabled("随机强化选中此干员")) return State::triggered;
        for (auto attr : {"atk", "def", "max_hp"}) {
            auto it = e.numbers.find(std::string("multiplier@") + attr);
            if (it != e.numbers.end()) out.attributes[attr].percent += it->second * stacks(*n);
        }
        return State::counted;
    }
    if (k == "inspiration_spike") { out.spike_hp = .5; return State::counted; }
    if (k == "inspiration_on_damage" || k == "inspiration_random") {
        if (!enabled(k == "inspiration_random" ? "被选中的三名干员之一" : "受伤后 5 秒内"))
            return State::triggered;
        out.attributes["field.attack_speed"].flat += val("attack_speed");
        out.attributes["field.def"].percent += val("def");
        out.attributes["field.magic_resistance"].flat += val("magic_resistance");
        return State::counted;
    }
    if (k == "global_buff_normal" && sub == "rogue_5_left_or_right_most_tile_col[attri_up]") {
        const bool both = src.id.find("_F_09_") != std::string::npos;
        if (both && val("sequence_select") == 1) return State::inactive;
        if (!enabled(both ? "最左或最右列化境地块" :
            val("sequence_select") == 1 ? "最左列化境地块" : "最右列化境地块")) return State::triggered;
        out.attributes["field.atk"].percent += val("atk");
        out.attributes["field.def"].percent += val("def");
        out.attributes["field.max_hp"].percent += val("max_hp");
        out.attributes["field.attack_speed"].flat += val("attack_speed");
        return State::counted;
    }
    if (k == "global_buff_normal" && sub == "rogue_5_character_sp_zone_attri_up") {
        if (!enabled("岁兽残识内", sky)) return State::triggered;
        out.attributes["field.attack_speed"].flat += val("attack_speed");
        return State::counted;
    }
    if (k == "global_buff_normal" || k == "char_ability_new") {
        const auto& name = sub;
        if (name == "atk_up_on_skill_start" || name == "rogue_5_atk_up_when_skill_start[global]") {
            if (!enabled(name == "atk_up_on_skill_start" ? "技能开启时的短时加攻" : "特殊地块上开启技能",
                         name == "atk_up_on_skill_start" || env.special_tile)) return State::triggered;
            if (val("duration") <= 0) return State::conditional;
            out.opening.push_back({val("atk"), val("duration")});
            return State::timed;
        }
        if (name == "atk_up_on_skill_start[stacked]") {
            if (!enabled("技能已开启，按使用次数叠加", true)) return State::triggered;
            const int count = stacks(val("max_stack_cnt"), env.uses);
            out.stacked_atk += val("atk") * count;
            out.previous_atk += val("atk") * (count - 1);
            return State::timed;
        }
        if (name == "rogue_6_enemy_hp_savage" && val("max_hp") > 0) {
            out.resident_hp *= val("max_hp");
            return State::timed;
        }
        if (name == "rogue_6_char_first_damage" && val("damage_scale") > 0) {
            if (!enabled("首次命中该目标", env.fresh_enemy)) return State::triggered;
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
        if (name == "atk_up_when_atk_in_ammo_skill_state" || name == "ammo_skill_start_attri_up" ||
            name == "add_remaining_ammo_by_max_ratio") {
            if (!env.ammo_skills) return State::mismatch;
            if (!enabled("弹药技能期间", true)) return State::triggered;
            if (name == "atk_up_when_atk_in_ammo_skill_state") {
                out.ammo_atk += val("atk");
                out.ammo_limit += val("atk") * val("max_stack_cnt");
            } else if (name == "ammo_skill_start_attri_up") {
                out.ammo_speed += val("attack_speed");
                out.ammo_seconds = std::max(out.ammo_seconds, val("duration"));
            } else out.ammo_refill += val("ammo_add_ratio");
            return State::timed;
        }
        if (name == "rogue_6_sniper_book" && val("duration") > 0) {
            if (!enabled("技能开启时的短时加攻", true)) return State::triggered;
            out.opening.push_back({val("atk"), val("duration")});
            return State::timed;
        }
        if (name == "enemy_weak[levitateandmassloss]" ||
            name == "rogue_4_enemy_weak[levitateunbalancemasslossenter]") {
            if (!enabled("敌人进入易伤状态")) return State::triggered;
            out.weak = std::max(out.weak, val("damage_scale"));
            return State::counted;
        }
        if (name == "rogue_6_special_book_physics" || name == "rogue_6_special_book_magic") {
            if (!enabled("目标处于对应脆弱状态")) return State::triggered;
            auto& value = name.ends_with("magic") ? out.arts_weak : out.physical_weak;
            value = std::max(value, val("damage_scale"));
            return State::counted;
        }
        if (name == "enemy_damage_resistance[inf]") {
            out.attributes["enemy.resist"].scale *= std::clamp(1 - val("damage_resistance"), 0., 1.);
            return State::counted;
        }
        if (name == "enemy_damage_scale[ep]" || name.starts_with("enemy_take_element_damage_up")) {
            if (name == "enemy_damage_scale[ep]") out.attributes["enemy.ep"].scale *= val("ep_damage_scale", 1);
            else out.attributes["enemy.element"].scale *= val("damage_scale", 1);
            return State::counted;
        }
        if (name == "rogue_1_damage_scale_by_distance" || name == "rogue_5_enemy_damage_scale_by_distance" ||
            name == "rogue_6_damage_scale_by_distance") {
            if (!enabled(name == "rogue_1_damage_scale_by_distance" ? "远距离，按最高增伤" : "近距离，按最高增伤"))
                return State::triggered;
            out.attributes["enemy.incoming"].scale *= 1 + val("damage_scale");
            return State::counted;
        }
        if (name == "rogue_6_char_shield_damage_scale" || name == "damage_scale_magic_physical[when_block]" ||
            name == "damage_scale[filter_tag]" || name == "rogue_4_damage_scale[tag]") {
            bool block = name == "damage_scale_magic_physical[when_block]";
            if (!enabled(block ? "目标正被自身阻挡" : name == "rogue_6_char_shield_damage_scale" ?
                         "拥有屏障" : "命中指定类别的目标")) return State::triggered;
            out.attributes[block ? "damage.block" : "damage.out"].scale *= val("damage_scale", 1);
            return State::counted;
        }
        if (name == "rogue_6_sniper_book_2" || name == "atk_scale[filter_tag]") {
            if (!enabled(name == "rogue_6_sniper_book_2" ? "攻击正前方直线目标" : "命中指定类别的目标"))
                return State::triggered;
            out.attributes["power.out"].scale *= val("atk_scale", 1);
            return State::counted;
        }
        if (name == "rogue_5_next_atk_up[evade_or_block]") {
            if (!enabled("闪避或抵挡后的下一击")) return State::triggered;
            out.first_damage *= val("damage_scale", 1);
            return State::timed;
        }
        if (name == "rogue_5_attack_speed_up_not_in_skill" || name == "rogue_1_attack_up_after_skill") {
            if (!enabled("技能未开启期间累计")) return State::triggered;
            const int n = stacks(val("max_stack_cnt"));
            out.previous_atk += n * val("atk");
            if (val("attack_speed")) out.attributes["field.speed_idle"].flat += val("attack_speed") * n;
            return State::timed;
        }
        if (name == "rogue_2_hp_ratio_to_attr_add[atk]" || name == "rogue_2_hp_ratio_to_attr_add[attack_speed]" ||
            name == "passive_hp_ratio_to_attr_add[atk]") {
            if (!enabled(val("max_atk") > val("min_atk") ? "满血，取最高加成" : "低血量，取最高加成"))
                return State::triggered;
            out.attributes["field.atk"].percent += std::max(val("max_atk"), val("min_atk"));
            out.attributes["field.attack_speed"].flat += std::max(val("max_attack_speed"), val("min_attack_speed"));
            return State::counted;
        }
        static const Labels conditional{
            {"atk_up_locate_on_begin_tile","部署在敌方出发点"}, {"first_deploy_char_attri_up","首位部署"},
            {"rogue_2_attr_up[evade]","闪避后"}, {"rogue_2_attr_up_2[evade]","闪避后"},
            {"rogue_5_attr_up[evade]","闪避后"}, {"rogue_3_atk_speed_boost[when_take_dmg]","受伤后"},
            {"rogue_5_character_in_candle_holder_common_buff","伺烛客效果生效"},
            {"atkup[blockjustone]","阻挡一个敌人"}, {"atkanddefup[blocktwoormore]","阻挡至少两个敌人"},
            {"atkspeedupandevade[blockthreeormore]","阻挡至少三个敌人"},
            {"rogue_5_get_atk_when_blocked[stack]","正在阻挡"}, {"rogue_5_attribute_up_when_take_damage","受伤叠层"},
            {"rogue_6_char_kill_target[attack_speed]","击倒敌人后"}, {"rogue_6_relic_employ","应急干员"},
            {"rogue_2_attr_up[limited]","处于限时强化"}, {"rogue_2_attr_up[limited][effect]","处于限时强化"},
            {"rogue_5_attri_up_limit_game_time","战斗开场强化"}, {"rogue_6_relic_after_play_time","战斗开场强化"},
            {"rogue_2_attribute_up_2[random_tile]","部署于强化地块"}, {"rogue_4_finaldefense[end_tile]","目标点上"},
            {"attackspeedup[noallyinrange]","范围内无友军"}, {"attackspeedup[nocharinrange]","范围内无干员"},
            {"rogue_2_attack_speed_up[no_ally_in_range]","范围内无友军"}, {"atkup[noallyinrange]","范围内无友军"},
            {"rogue_2_attack_speed_up[life_point]","满足目标生命条件"}, {"rogue_4_attack_speed_up[life_point]","满足目标生命条件"},
            {"rogue_3_rangedatkup","相邻干员数"}, {"rogue_3_rangedatkspeedup","相邻干员数"},
            {"rogue_3_increasemaxhpwhenhavingshield","持有护盾"}, {"rogue_6_char_invisible_aura","隐匿强化生效"},
            {"rogue_2_atk_up_on_output_damage[stack]","造成伤害叠层"}, {"rogue_4_special_hand[time]","部署时间叠层"},
            {"rogue_4_pioneer_hand[skill]","技能叠层"}, {"rogue_6_caster_book","触发施法强化"},
            {"rogue_3_relic_book_4","在场近卫数"}, {"rogue_3_relic_book_6","在场狙击数"}
        };
        if (auto it = conditional.find(name); it != conditional.end()) {
            if (!enabled(it->second)) return State::triggered;
            const double cap = name == "rogue_3_rangedatkup" || name == "rogue_3_rangedatkspeedup" ?
                4 : val("max_stack_cnt", val("max_valid_stack_cnt", 1));
            const int count = stacks(cap);
            for (auto attr : {"atk", "max_hp", "def"}) {
                const double value = val(attr) + (std::string_view(attr) == "atk" ? val("each_atk") : 0);
                if (value) out.attributes[std::string("field.") + attr].percent += count * value;
            }
            for (auto attr : {"attack_speed", "block_cnt", "magic_resistance"})
                if (val(attr)) out.attributes[std::string("field.") + attr].flat += count * val(attr);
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
        auto& stat = rank ? out.ranked[rank][field] : out.attributes[key];
        if (field == "attack_speed") stat.flat += v;
        else stat.percent += v >= 1 ? v - 1 : v;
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

bool add_forecast(Run& run, const Outside& row, Source src) {
    if (run.in_battle || !row.selected || src.id.empty() || src.effects.empty()) return false;
    if (std::any_of(run.sources.begin(), run.sources.end(),
        [&](const auto& existing) { return existing.id == src.id; })) return false;
    if (row.layer >= 0) src.layer = row.layer;
    if (row.kind == "通宝") {
        // The stored counter can represent draws, exchanges, or inventory size.
        // Only the draw counter is known to start at one on a drawn coin.
        for (auto& e : src.effects) if (e.key == "copper_unlock_layer") {
            if (!e.strings.contains("trig_layer")) src.layer = std::max(1, src.layer);
            if (auto m = e.numbers.find("max"); m != e.numbers.end() && m->second >= 0)
                src.layer = std::min(src.layer, int(std::min(m->second, 10000.)));
        }
    }
    src.owned = false;
    if (!row.name.empty() && !src.id.starts_with("rogue_5_gild_")) src.name = row.name;
    if (src.usage.empty()) src.usage = row.usage;
    run.sources.push_back(std::move(src));
    return true;
}

Source inspiration(const std::string& id) {
    // The fragment table stores descriptions separately from battle inputs.
    Source item{id};
    item.owned = false;
    if (!id.starts_with("rogue_4_fragment_F_")) return item;
    const auto n = id.substr(19);
    auto attr = [&](const char* key, double value, bool pct = false) {
        item.effects.push_back({pct ? "char_attribute_mul" : "char_attribute_add", {{key, value}}});
    };
    if (n == "02" || n == "19") attr("attack_speed", n == "02" ? 35 : 15);
    if (n == "04") item.effects.push_back({"inspiration_on_damage", {{"attack_speed",50}},
                                            {{"selector.buildable", "melee"}}});
    if (n == "05" || n == "07") attr("base_force_level", n == "05" ? 2 : 1);
    if (n == "09") item.effects.push_back({"level_char_limit_add", {{"value", 1}}});
    if (n == "10" || n == "11") attr("max_hp", n == "10" ? .15 : .3, true);
    if (n == "12" || n == "13" || n == "14") attr("atk", n == "12" ? .1 : n == "13" ? .2 : .3, true);
    if (n == "14") attr("max_hp", .5, true);
    if (n == "20") attr("respawn_time", -.2, true);
    if (n == "21" || n == "22") attr("cost", n == "21" ? -2 : -3);
    if (n == "25") item.effects.push_back({"inspiration_spike", {{"max_hp", -.5}}});
    if (n == "26") item.effects.push_back({"inspiration_random", {{"attack_speed",100},{"def",.5},{"magic_resistance",25}}});
    return item;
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
