#include "reader.h"

#include <cstring>
#include <stdexcept>
#include <unordered_map>

namespace ark::is_stats {
namespace {

using Runtime = il2cpp::Runtime;
using Root = Runtime::Root;

void warn(std::string& into, const std::string& message) {
    if (into.size() < 400 && into.find(message) == std::string::npos) {
        if (!into.empty()) into += " / ";
        into += message;
    }
}

// All collection traversal is bounded. In particular a failed dictionary read is
// not a valid empty inventory.
struct View {
    Runtime& r;

    void* field(void* obj, const char* key) {
        return obj ? r.get_object(obj, key) : nullptr;
    }

    std::string text(void* obj, const char* key) {
        return r.string(field(obj, key));
    }

    std::string enum_name(void* data, const char* key) {
        Root boxed(r, field(data, key));
        return lower(r.string(r.call(boxed.get(), "ToString")));
    }

    double fp(void* box) {
        if (std::strcmp(r.class_name(r.checked_class(box)), "FP") != 0)
            throw std::runtime_error("Expected Torappu.FP");
        return r.unbox<std::int64_t>(box) / 4294967296.;
    }

    template<class F>
    void each(void* list, F fn) {
        Root hold(r, list);
        const int count = r.count(list);
        if (count > 2048) throw std::runtime_error("Unexpected list length");
        for (int i = 0; i < count; ++i) {
            Root item(r, r.at(list, i));
            if (item.get()) fn(item.get());
        }
    }

    template<class F>
    void dictionary(void* dict, F fn) {
        if (!dict) return;
        Root hold(r, dict);
        Root values(r, r.call(dict, "get_Values"));
        Root it(r, r.call(values.get(), "GetEnumerator"));
        int count = 0;
        while (r.unbox<bool>(r.call(it.get(), "MoveNext"))) {
            if (++count > 2048) throw std::runtime_error("Unexpected dictionary length");
            Root value(r, r.call(it.get(), "get_Current"));
            if (value.get()) fn(value.get());
        }
    }

    // Only reference-valued dictionaries with System.String keys are supported.
    void* lookup(void* dict, const std::string& id) {
        if (!dict || id.empty()) return nullptr;
        auto* klass = r.checked_class(dict);
        auto* getter = r.method(klass, "get_Item", 1, {"System.String"});
        if (r.class_is_value(r.class_from_type(r.method_return(getter))))
            throw std::runtime_error("Unexpected database value type");
        Root key(r, r.string_new(id.c_str()));
        void* value = nullptr;
        return r.unbox<bool>(r.call(dict, "TryGetValue", {key.get(), &value})) ? value : nullptr;
    }

    void* table(const char* name) {
        Root db(r, r.singleton(r.find("Torappu", name)));
        if (!r.unbox<bool>(r.call(db.get(), "get_inited"))) return nullptr;
        return r.call(db.get(), "get_data");
    }

    void* topic_detail(const std::string& topic) {
        Root db(r, table("RoguelikeTopicDB"));
        return lookup(field(db.get(), "details"), topic);
    }

    // The manager retains the same RoguelikeBuff objects as the input. This allows
    // a handler to be associated with its source without guessing from its key.
    using Layers = std::unordered_map<void*, int>;
    Layers handlers(void* mode) {
        Layers layers;
        Root manager(r, field(mode, "m_roguelikeManager"));
        auto* list = field(manager.get(), "m_relics");
        if (!list) throw std::runtime_error("m_relics unavailable");
        each(list, [&](void* handler) {
            auto* data = r.call(handler, "get_data");
            if (data) layers[data] = r.unbox<int>(r.call(handler, "get_stackLayer"));
        });
        return layers;
    }

    Effect effect(void* buff, const Layers* active) {
        Effect e;
        e.key = text(buff, "key");
        if (active) {
            auto found = active->find(buff);
            if (found == active->end()) e.inactive = true;
            else e.active_layer = found->second;
        }
        each(field(buff, "blackboard"), [&](void* pair) {
            auto key = lower(text(pair, "key"));
            auto str = text(pair, "valueStr");
            if (key.empty() || e.strings.contains(key) || e.numbers.contains(key))
                throw std::runtime_error("Ambiguous blackboard");
            if (str.empty()) e.numbers[key] = r.get<float>(pair, "value");
            else e.strings[key] = str;
        });
        return e;
    }

    void source(Run& run, void* detail, void* definition, std::string id,
                int layer, const Layers* active, bool owned = true) {
        auto& src = run.sources.emplace_back();
        src.id = std::move(id);
        src.layer = layer;
        src.owned = owned;
        try {
            Root item(r, lookup(field(detail, "items"), src.id));
            if (item.get()) {
                src.name = text(item.get(), "name");
                src.usage = text(item.get(), "usage");
            }
        } catch (const std::exception& ex) { warn(run.warning, ex.what()); }
        if (!definition) {
            warn(run.warning, "部分藏品仅有物品说明");
            return;
        }
        each(field(definition, "buffs"), [&](void* buff) {
            try {
                src.effects.push_back(effect(buff, active));
            } catch (const std::exception& ex) {
                warn(run.warning, ex.what());
                src.effects.push_back({text(buff, "key")});
            }
        });
    }

    // These inventories are context, not a second copy of the combat input.
    // Resolve each selected item through its theme's own IDs before forecasting.
    void outside(Run& run, void* current, void* detail) {
        if (run.topic != "rogue_3" && run.topic != "rogue_4" &&
            run.topic != "rogue_5" && run.topic != "rogue_6") return;
        auto item = [&](std::string id, const char* kind, const char* state, bool selected) -> Outside& {
            auto& row = run.outside.emplace_back();
            row.id = id;
            row.kind = kind;
            row.status = state;
            row.selected = selected;
            Root data(r, lookup(field(detail, "items"), id));
            if (data.get()) {
                row.name = text(data.get(), "name");
                row.usage = text(data.get(), "usage");
            }
            return row;
        };
        auto attach = [&](Outside& row, const std::string& id) {
            if (id.empty()) return;
            row.effects.push_back(id);
            if (run.in_battle || !row.selected) return;
            Root def(r, lookup(field(detail, "relics"), id));
            if (!def.get()) {
                if (row.kind == "灵感") add_forecast(run, row, inspiration(id));
                return;
            }
            Run tmp;
            source(tmp, detail, def.get(), id, 1, nullptr, false);
            if (!tmp.warning.empty()) warn(run.warning, tmp.warning);
            add_forecast(run, row, std::move(tmp.sources.front()));
        };
        Root module(r, field(current, "module"));
        if (run.topic == "rogue_3") {
            for (const auto& id : run.attached) {
                if (!id.starts_with("node_effect_")) continue;
                auto& row = item(id, "密文板", "所选节点", true);
                const auto tail = id.rfind('_');
                if (tail > 12 && tail != std::string::npos) {
                    const auto key = "rogue_3_totem_" + id.substr(12, tail - 12);
                    Root tile(r, lookup(field(detail, "items"), key));
                    if (tile.get()) row.name = text(tile.get(), "name");
                }
                attach(row, id);
            }
            Root box(r, field(module.get(), "totem"));
            each(field(box.get(), "totemPiece"), [&](void* piece) {
                auto id = text(piece, "id");
                if (!id.empty()) item(id, "密文板", r.get<bool>(piece, "used") ? "已使用" : "持有", false);
            });
        } else if (run.topic == "rogue_4") {
            Root box(r, field(module.get(), "fragment"));
            Root active(r, field(box.get(), "currInspiration"));
            const auto id = text(active.get(), "id");
            const auto inst = text(active.get(), "instId");
            if (!id.empty()) {
                auto& row = item(id, "灵感", run.in_battle ? "已使用" : "下次战斗", true);
                attach(row, id);
            }
            dictionary(field(box.get(), "fragments"), [&](void* piece) {
                const auto key = text(piece, "id");
                if (!key.starts_with("rogue_4_fragment_F_")) return;
                if (!inst.empty() && inst == text(piece, "index") && key == id) return;
                if (!r.get<bool>(piece, "used")) item(key, "灵感", "持有", false);
            });
        } else if (run.topic == "rogue_5") {
            Root db(r, table("RoguelikeTopicDB"));
            Root m(r, lookup(field(db.get(), "modules"), run.topic));
            Root defs(r, field(field(m.get(), "copper"), "copperData"));
            Root box(r, field(module.get(), "copper"));
            dictionary(field(box.get(), "bag"), [&](void* coin) {
                const auto id = text(coin, "id");
                if (id.empty()) return;
                const bool drawn = r.get<bool>(coin, "isDrawn");
                auto& row = item(id, "通宝", drawn ? "已投出" : "钱盒内", drawn);
                row.layer = std::clamp(r.get<int>(coin, "layer"), 0, 10000);
                if (!drawn) return;
                Root data(r, lookup(defs.get(), id));
                // A gilded coin can carry a separate secondary effect.
                each(field(data.get(), "buffItemIdList"), [&](void* key) { attach(row, r.string(key)); });
            });
        } else {
            Root box(r, field(module.get(), "scrap"));
            Root vehicle(r, field(box.get(), "activeVehicle"));
            const auto loaded = text(vehicle.get(), "instId");
            dictionary(field(box.get(), "inventory"), [&](void* piece) {
                const auto id = text(piece, "id");
                if (!id.starts_with("rogue_6_scrap_P_")) return;
                auto& row = item(id, "加工品", !loaded.empty() && loaded == text(piece, "instId") ?
                                 "已装载" : "零件箱", false);
                // Activation also depends on the move and destination. Only
                // the battle input confirms it. Inventory cannot prove it.
                row.effects.push_back("rogue_6_feature_" + id.substr(8));
            });
        }
        std::stable_sort(run.outside.begin(), run.outside.end(),
            [](const Outside& a, const Outside& b) { return a.selected && !b.selected; });
    }

    Run battle_run(void* mode) {
        Run run;
        run.in_battle = true;
        Root input(r, field(mode, "m_input"));
        if (!input.get()) throw std::runtime_error("RoguelikeInput unavailable");
        Root meta(r, field(input.get(), "meta"));
        run.topic = text(meta.get(), "topicId");
        if (run.topic == "rogue_4" && r.class_field(r.checked_class(meta.get()), "hasInspiration"))
            run.has_inspiration = r.get<bool>(meta.get(), "hasInspiration");
        run.gold = r.get<int>(meta.get(), "gold");
        run.hope = r.get<int>(meta.get(), "remainPopulation");
        if (r.class_field(r.checked_class(meta.get()), "scrapInventoryCount"))
            run.scrap = r.get<int>(meta.get(), "scrapInventoryCount");
        if (r.class_field(r.checked_class(meta.get()), "scrapInventoryValue"))
            run.scrap_value = r.get<int>(meta.get(), "scrapInventoryValue");
        if (r.class_field(r.checked_class(meta.get()), "scrapInventoryLimit"))
            run.scrap_limit = r.get<int>(meta.get(), "scrapInventoryLimit");
        Root detail;
        try {
            detail = Root(r, topic_detail(run.topic));
        } catch (const std::exception& ex) { warn(run.warning, ex.what()); }
        std::optional<Layers> active;
        try {
            active = handlers(mode);
        } catch (const std::exception& ex) {
            warn(run.warning, "未能确认处理器，按输入预估");
            warn(run.warning, ex.what());
        }
        const auto* live = active ? &*active : nullptr;
        each(field(input.get(), "relicBuffs"), [&](void* row) {
            Root def(r, field(row, "relicData"));
            source(run, detail.get(), def.get(), text(def.get(), "id"), r.get<int>(row, "layer"), live);
        });
        each(field(input.get(), "extraBuffs"), [&](void* row) {
            source(run, detail.get(), row, text(row, "id"), r.get<int>(row, "layer"), live, false);
        });
        for (auto& src : run.sources)
            if (!outside_kind(src.id).empty()) src.owned = false;
        Source outer{"outerBuffs", "本场外围效果"};
        outer.owned = false;
        each(field(input.get(), "outerBuffs"), [&](void* row) {
            try { outer.effects.push_back(effect(row, live)); }
            catch (const std::exception& ex) { warn(run.warning, ex.what()); }
        });
        if (!outer.effects.empty()) run.sources.push_back(std::move(outer));
        return run;
    }

    void add_operator(Run& run, void* chars, const std::string& id) {
        if (id.empty() || run.roster.contains(id)) return;
        auto& op = run.roster[id];
        op.id = id;
        Root data(r, lookup(chars, id));
        if (data.get()) {
            op.name = text(data.get(), "name");
            op.role = {enum_name(data.get(), "profession"), enum_name(data.get(), "position"),
                       text(data.get(), "subProfessionId"), id};
        }
    }

    void deck(Run& run, void* controller) {
        int side = r.enum_value(r.find("Torappu", "PlayerSide"), "DEFAULT");
        auto* getter = r.method(r.checked_class(controller), "GetDeck", 1, {"Torappu.PlayerSide"});
        Root deck(r, r.invoke(getter, controller, {&side}));
        if (!deck.get()) return;
        Root chars(r, table("CharacterDB"));
        each(r.call(deck.get(), "get_cards"), [&](void* card) {
            add_operator(run, chars.get(), r.string(r.call(card, "get_key")));
        });
        each(r.call(controller, "get_playerDataList"), [&](void* player) {
            if (r.get<int>(player, "playerSide") != side) return;
            each(field(player, "characters"), [&](void* row) {
                const auto id = text(row, "id");
                if (!id.starts_with("char_")) return;
                add_operator(run, chars.get(), id);
                try { training(run, row, run.roster.at(id)); }
                catch (const std::exception& ex) { warn(run.warning, ex.what()); }
            });
        });
    }

    // A visible detail panel owns the selection. Both special themes have their
    // own GameObject instead of the base view's RectTransform.
    bool focus_view(Run& run, const char* ns, const char* name, bool custom) {
        auto* type = r.find(ns, name);
        Root managed(r, r.type_object(r.class_type(type)));
        auto* find = r.method(r.find("UnityEngine", "Object"), "FindObjectOfType", 1, {"System.Type"});
        Root view(r, r.invoke(find, nullptr, {managed.get()}));
        if (!view.get() || !r.unbox<bool>(r.call(view.get(), "get_isActiveAndEnabled"))) return false;
        Root panel(r, field(view.get(), custom ? "_panelBattleInfoNode" : "_panelBattleInfo"));
        if (!panel.get()) return false;
        auto* go = custom ? panel.get() : r.call(panel.get(), "get_gameObject");
        if (!go || !r.unbox<bool>(r.call(go, "get_activeInHierarchy"))) return false;
        Root model(r, field(view.get(), "m_cacheModel"));
        if (!model.get()) return false;
        const auto topic = text(model.get(), "topicId");
        if (!topic.empty() && topic != run.topic) return false;
        const auto id = text(model.get(), "focusStageId");
        const auto active = r.string(r.call(model.get(), "GetActiveFocusStageId"));
        const auto displayed = custom ? active : r.string(r.call(view.get(), "get_cacheStageId"));
        if (!active.empty() && !displayed.empty() && active != displayed) return false;
        run.focus = !displayed.empty() ? displayed : !active.empty() ? active : id;
        run.focus_zone = text(model.get(), "zoneId");
        if (run.topic == "rogue_3") {
            try {
                Root node(r, field(model.get(), "focusNode"));
                each(field(node.get(), "attach"), [&](void* item) {
                    auto key = r.string(item);
                    if (!key.empty()) run.attached.push_back(key);
                });
            } catch (const std::exception&) { warn(run.warning, "未读到当前节点附加效果"); }
        }
        Root info(r, field(model.get(), "detailInfo"));
        each(field(info.get(), "battleList"), [&](void* value) {
            auto key = r.string(value);
            if (!key.empty() && run.alternatives.size() < 32) run.alternatives.push_back(key);
        });
        if (run.focus.empty() && run.alternatives.size() == 1) run.focus = run.alternatives[0];
        return !run.focus.empty() || !run.alternatives.empty();
    }

    void focused_stage(Run& run) {
        try {
            if (run.topic == "rogue_5" &&
                focus_view(run, "Torappu.UI.Roguelike.RL05", "RL05FocusSkyNodePlugin", true)) return;
            if (run.topic == "rogue_6" &&
                focus_view(run, "Torappu.UI.Roguelike.RL06", "RL06FocusViewPlugin", true)) return;
        } catch (const std::exception&) { /* Try the shared view on other client versions. */ }
        focus_view(run, "Torappu.UI.Roguelike", "RoguelikeFocusView", false);
    }

    void skill_levels(void* row, Operator& op) {
        const int base = r.get<int>(row, "mainSkillLvl");
        Root skills(r, r.call(row, "GetCurSkills"));
        if (!skills.get() || base < 1 || base > 10) return;
        const int count = std::min(3, r.count(skills.get()));
        std::array<int, 3> ranks{};
        for (int i = 0; i < count; ++i) {
            Root skill(r, r.at(skills.get(), i));
            if (!skill.get() || !r.get<bool>(skill.get(), "unlock")) continue;
            const int master = op.phase >= 2 ? std::clamp(r.get<int>(skill.get(), "specializeLevel"), 0, 3) : 0;
            ranks[i] = std::min(op.phase < 1 ? 4 : op.phase < 2 ? 7 : 10, base + master);
            if (i + 1 == op.skill_index && !op.skill_rank) {
                op.skill = text(skill.get(), "skillId");
                op.skill_rank = ranks[i];
            }
        }
        op.ranks = ranks;
        op.skills_read = count > 0;
    }

    void battle_module(void* row, Operator& op) {
        Root list(r, field(row, "uniEquipQueries"));
        if (!list.get()) return;
        each(list.get(), [&](void* eq) {
            const auto id = text(eq, "key");
            if (id.starts_with("uniequip_001_")) op.module_read = true;
            if (op.module_level == 0) op.set_module(id, r.get<int>(eq, "level"), "出战");
        });
    }

    void troop_module(void* row, Operator& op) {
        // The active template can be empty. Read the equipped ID, then its
        // matching level. Never substitute a different unlocked module.
        const auto current = text(row, "currentTmpl");
        std::vector<std::string> keys;
        if (!current.empty()) keys.push_back(current);
        if (current != op.id) keys.push_back(op.id);
        if (current.empty()) keys.emplace_back();
        for (const auto& id : keys) {
            Root key(r, r.string_new(id.c_str()));
            Root patch;
            std::string eq;
            try {
                patch = Root(r, lookup(field(row, "tmpl"), id));
                eq = text(patch.get(), "currentEquip");
            } catch (const std::exception&) {}
            if (eq.empty()) {
                try { eq = r.string(r.call(row, "GetEquipId", {key.get()})); }
                catch (const std::exception&) { continue; }
            }
            if (eq.empty()) continue;
            if (eq.starts_with("uniequip_001_")) { op.module_read = true; return; }
            if (!op.module.empty() && op.module != eq) continue;
            int level = 0;
            try {
                Root db(r, patch.get() ? field(patch.get(), "equip") : r.call(row, "GetEquips", {key.get()}));
                Root info(r, lookup(db.get(), eq));
                if (info.get()) level = r.get<int>(info.get(), "level");
            } catch (const std::exception&) {}
            if (level < 1 || level > 3) {
                try { level = r.unbox<int>(r.call(row, "GetCurEquipLevel", {key.get()})); }
                catch (const std::exception&) {}
            }
            if (op.set_module(eq, level, "本局队伍")) return;
        }
    }

    void training(Run& run, void* row, Operator& op) {
        op.level = r.get<int>(row, "level");
        op.phase = r.get<int>(row, "evolvePhase");
        op.potential = std::clamp(r.get<int>(row, "potentialRank"), 0, 5) + 1;
        if (run.in_battle) {
            op.trust = std::clamp(r.get<int>(row, "favorBattlePhase"), 0, 50);
            Root skill(r, field(row, "mainSkill"));
            if (skill.get()) {
                op.skill_index = r.get<int>(row, "mainSkillIndex") + 1;
                op.skill_rank = r.get<int>(skill.get(), "level");
                op.skill = text(skill.get(), "skillId");
            }
            battle_module(row, op);
            return;
        }
        op.favor = r.get<int>(row, "favorPoint");
        try { troop_module(row, op); }
        catch (const std::exception& ex) { warn(run.warning, ex.what()); }
        try { op.skill_index = r.unbox<int>(r.call(row, "GetDefaultSkillIndex")) + 1; }
        catch (const std::exception&) {}
        skill_levels(row, op);
    }

    // Resolve zone keys through the active map, then walk the actual path
    // backwards for side areas. Never derive depth from a sky/portal suffix.
    void location(Run& run, void* current) {
        locate(run, run.focus_zone, "所选区域");
        if (run.floor) return;
        Root zones(r, field(field(current, "map"), "zones"));
        Root player(r, field(current, "player"));
        Root cursor(r, field(player.get(), "cursor"));
        if (!zones.get() || !player.get()) return;
        r.method(r.checked_class(zones.get()), "get_Item", 1, {"System.Int32"});
        auto visit = [&](int index, const char* source) {
            void* zone = nullptr;
            if (r.unbox<bool>(r.call(zones.get(), "TryGetValue", {&index, &zone})) && zone) {
                Root hold(r, zone);
                locate(run, text(hold.get(), "id"), source);
            }
        };
        int last = -1;
        if (cursor.get()) {
            last = r.get<int>(cursor.get(), "zone");
            visit(last, "当前地图");
        }
        if (run.floor) return;
        Root trace(r, field(player.get(), "trace"));
        if (!trace.get()) return;
        const int total = r.count(trace.get());
        for (int i = total - 1; !run.floor && i >= std::max(0, total - 128); --i) {
            Root step(r, r.at(trace.get(), i));
            if (!step.get()) continue;
            int index = r.get<int>(step.get(), "zone");
            if (index == last) continue;
            visit(index, "探索路径");
            last = index;
        }
    }

    void context(Run& run, void* current, void* game) {
        try { run.started = r.get<std::int64_t>(game, "start"); }
        catch (const std::exception&) {}
        try { run.grade = r.get<int>(game, "modeGrade"); }
        catch (const std::exception&) { warn(run.warning, "未读到难度"); }
        try { location(run, current); }
        catch (const std::exception&) { /* Stage ID or manual depth can still be used. */ }
    }

    // The battle deck only has the equipped skill. Join the matching run's
    // troop for the other slots without replacing battle attributes or relics.
    void battle_context(Run& run) {
        Root player(r, r.singleton(r.find("Torappu", "PlayerData")));
        Root model(r, r.call(player.get(), "get_data"));
        Root current(r, field(field(model.get(), "rlv2"), "current"));
        Root game(r, field(current.get(), "game"));
        if (run.topic.empty() || run.topic != text(game.get(), "theme")) return;
        context(run, current.get(), game.get());
        try {
            Root detail(r, topic_detail(run.topic));
            outside(run, current.get(), detail.get());
        } catch (const std::exception& ex) { warn(run.warning, ex.what()); }
        dictionary(field(field(current.get(), "troop"), "chars"), [&](void* row) {
            auto it = run.roster.find(text(row, "charId"));
            if (it == run.roster.end()) return;
            auto& op = it->second;
            if (op.phase != r.get<int>(row, "evolvePhase") || op.level != r.get<int>(row, "level")) return;
            if (!op.module_read || (!op.module.empty() && !op.module_level)) {
                try { troop_module(row, op); }
                catch (const std::exception& ex) { warn(run.warning, ex.what()); }
            }
            try { skill_levels(row, op); }
            catch (const std::exception& ex) { warn(run.warning, ex.what()); }
        });
    }

    Run inventory() {
        Run run;
        Root player(r, r.singleton(r.find("Torappu", "PlayerData")));
        Root model(r, r.call(player.get(), "get_data"));
        Root current(r, field(field(model.get(), "rlv2"), "current"));
        Root game(r, field(current.get(), "game"));
        run.topic = text(game.get(), "theme");
        if (run.topic.empty()) return run;
        try { focused_stage(run); }
        catch (const std::exception& ex) { warn(run.warning, "自动识别节点不可用，可手选关卡"); }
        context(run, current.get(), game.get());
        if (run.topic == "rogue_6") {
            try {
                Root box(r, field(field(current.get(), "module"), "scrap"));
                Root items(r, field(box.get(), "inventory"));
                if (items.get()) {
                    int count = 0;
                    long long total = 0;
                    dictionary(items.get(), [&](void* entry) {
                        ++count;
                        total += r.get<int>(entry, "value");
                    });
                    run.scrap_limit = r.get<int>(box.get(), "limit");
                    run.scrap = count;
                    run.scrap_value = int(std::clamp(total, 0LL, 100000000LL));
                }
            } catch (const std::exception&) { warn(run.warning, "请手填零件箱数据"); }
        }
        Root properties(r, field(field(current.get(), "player"), "property"));
        if (properties.get()) {
            run.gold = r.get<int>(properties.get(), "gold");
            try {
                Root pop(r, field(properties.get(), "population"));
                if (pop.get()) run.hope = r.get<int>(pop.get(), "max") - r.get<int>(pop.get(), "cost");
            } catch (const std::exception&) { warn(run.warning, "未读到希望"); }
        }
        Root detail;
        try { detail = Root(r, topic_detail(run.topic)); }
        catch (const std::exception& ex) { warn(run.warning, ex.what()); }
        if (!detail.get()) warn(run.warning, "主题表未就绪，暂时只显示藏品 ID");
        auto* relics = field(field(current.get(), "inventory"), "relic");
        if (!relics) warn(run.warning, "背包尚未就绪");
        try { dictionary(relics, [&](void* row) {
            auto id = text(row, "id");
            Root def(r, lookup(field(detail.get(), "relics"), id));
            const bool regular = outside_kind(id).empty();
            source(run, detail.get(), def.get(), id, r.get<int>(row, "layer"), nullptr, regular);
        }); } catch (const std::exception& ex) { warn(run.warning, ex.what()); }
        try { outside(run, current.get(), detail.get()); }
        catch (const std::exception& ex) { warn(run.warning, ex.what()); }
        try {
            Root chars(r, table("CharacterDB"));
            dictionary(field(field(current.get(), "troop"), "chars"), [&](void* row) {
                const auto id = text(row, "charId");
                if (id.empty()) return;
                add_operator(run, chars.get(), id);
                auto& op = run.roster.at(id);
                try { training(run, row, op); }
                catch (const std::exception& ex) { warn(run.warning, ex.what()); }
            });
        }
        catch (const std::exception& ex) { warn(run.warning, ex.what()); }
        return run;
    }

    Operator read_operator(void* unit) {
        Operator op;
        op.id = r.string(r.call(unit, "get_characterId"));
        Root data(r, r.call(unit, "get_data"));
        op.name = text(data.get(), "nameCn");
        op.role = {enum_name(data.get(), "profession"),
                   enum_name(data.get(), "deployPositionFromData"), {}, op.id};
        op.interval = fp(r.call(unit, "get_attackTime"));
        Root attrs(r, r.call(unit, "get_attributes"));
        static constexpr const char* names[] = {"MAX_HP", "ATK", "DEF", "MAGIC_RESISTANCE", "ATTACK_SPEED"};
        auto* attr_type = r.find("Torappu", "AttributeType");
        for (size_t i = 0; i < op.raw.size(); ++i) {
            int key = r.enum_value(attr_type, names[i]);
            op.raw[i] = fp(r.call(attrs.get(), "GetRawValue", {&key}));
            op.current[i] = fp(r.call(attrs.get(), "GetValue", {&key}));
        }
        if (r.call(unit, "get_skill")) {
            Root skill(r, r.call(unit, "get_skillData"));
            op.skill = text(skill.get(), "skillId");
            op.active = r.unbox<bool>(r.call(unit, "get_isInSkillState"));
        }
        try { battle_module(data.get(), op); }
        catch (const std::exception&) {}
        op.deployed = true;
        return op;
    }

    Enemy read_enemy(void* unit) {
        Enemy e;
        e.uid = r.unbox<std::uint32_t>(r.call(unit, "get_instanceUid"));
        e.id = r.string(r.call(unit, "get_id"));
        e.hp = fp(r.call(unit, "get_hp"));
        e.max_hp = fp(r.call(unit, "get_maxHp"));
        e.def = fp(r.call(unit, "get_def"));
        e.mr = fp(r.call(unit, "get_magicResistance"));
        e.hidden = r.unbox<bool>(r.call(unit, "get_isHidden")) ||
                   r.unbox<bool>(r.call(unit, "get_isDisappeared"));
        Root grid(r, r.call(unit, "get_gridPosition"));
        e.row = r.get<int>(grid.get(), "row");
        e.col = r.get<int>(grid.get(), "col");
        Root data(r, r.call(unit, "get_data"));
        e.name = text(data.get(), "name");
        return e;
    }

    void units(Snapshot& out, void* manager, bool friendly) {
        auto* type = r.find("Torappu.Battle", friendly ? "Character" : "Enemy");
        Root list(r, r.call(manager, friendly ? "get_characters" : "get_enemies"));
        if (!list.get()) return;
        const int count = r.unbox<int>(r.call(list.get(), "get_count"));
        if (count < 0 || count > 4096) throw std::runtime_error("Unexpected unit count");
        auto* get = r.method(r.checked_class(list.get()), "get_Item", 1, {"System.Int32"});
        for (int i = 0; i < count; ++i) {
            try {
                Root unit(r, r.invoke(get, list.get(), {&i}));
                if (!unit.get() || !r.class_assignable(type, r.object_class(unit.get()))) continue;
                if (!r.unbox<bool>(r.call(unit.get(), friendly ? "get_alive" : "get_isAlive"))) continue;
                if (friendly) {
                    Operator op = read_operator(unit.get());
                    if (!op.id.empty()) {
                        out.deployed.push_back(op);
                        out.units[op.id] = std::move(op);
                    }
                } else {
                    out.enemies.push_back(read_enemy(unit.get()));
                }
            } catch (const std::exception& ex) { warn(out.error, ex.what()); }
        }
    }
};

} // namespace

Snapshot Reader::sample() {
    auto& r = runtime_;
    if (!ready_) {
        r.initialize();
        ready_ = true;
    }
    Runtime::Attachment attachment(r);
    View view{r};
    Snapshot out;
    auto* klass = r.find("Torappu.Battle", "BattleController");
    Root controller(r, r.invoke(r.method(klass, "get_instanceOrNull", 0), nullptr));
    if (!controller.get() || view.enum_name(controller.get(), "m_state") != "playing") {
        out.run = view.inventory();
        return out;
    }
    out.battle = true;
    {
        Root mode(r, view.field(controller.get(), "m_gameMode"));
        if (mode.get() && r.class_field(r.object_class(mode.get()), "m_input") &&
            r.class_field(r.object_class(mode.get()), "m_roguelikeManager")) {
            try {
                out.run = view.battle_run(mode.get());
                try { view.deck(out.run, controller.get()); }
                catch (const std::exception& ex) { warn(out.error, ex.what()); }
                try { view.battle_context(out.run); }
                catch (const std::exception& ex) { warn(out.run.warning, ex.what()); }
                out.run.level_id = r.string(r.call(controller.get(), "get_levelId"));
            } catch (const std::exception& ex) { warn(out.error, ex.what()); }
        }
    }
    Root manager(r, r.call(controller.get(), "get_unitManager"));
    if (manager.get()) {
        for (bool friendly : {true, false}) {
            try { view.units(out, manager.get(), friendly); }
            catch (const std::exception& ex) { warn(out.error, ex.what()); }
        }
        for (auto& [id, op] : out.units) {
            auto it = out.run.roster.find(id);
            if (it != out.run.roster.end()) {
                op.role.branch = it->second.role.branch;
                if (op.module_level > 0)
                    it->second.set_module(op.module, op.module_level, "场上干员");
            }
        }
    }
    return out;
}

} // namespace ark::is_stats
