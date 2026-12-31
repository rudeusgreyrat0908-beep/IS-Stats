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
            warn(run.warning, "部分藏品缺少配置，未计入");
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

    Run battle_run(void* mode) {
        Run run;
        run.in_battle = true;
        Root input(r, field(mode, "m_input"));
        if (!input.get()) throw std::runtime_error("RoguelikeInput unavailable");
        Root meta(r, field(input.get(), "meta"));
        run.topic = text(meta.get(), "topicId");
        run.gold = r.get<int>(meta.get(), "gold");
        run.hope = r.get<int>(meta.get(), "remainPopulation");
        if (r.class_field(r.checked_class(meta.get()), "scrapInventoryCount"))
            run.scrap = r.get<int>(meta.get(), "scrapInventoryCount");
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
    }

    // Read only a visible battle detail panel. A cursor can describe a previously
    // visited node, and a cached view may survive after the popup has been hidden.
    std::string focused_stage(const std::string& topic) {
        auto* type = r.find("Torappu.UI.Roguelike", "RoguelikeFocusView");
        Root managed(r, r.type_object(r.class_type(type)));
        auto* find = r.method(r.find("UnityEngine", "Object"), "FindObjectOfType", 1, {"System.Type"});
        Root view(r, r.invoke(find, nullptr, {managed.get()}));
        if (!view.get() || !r.unbox<bool>(r.call(view.get(), "get_isActiveAndEnabled"))) return {};
        Root panel(r, field(view.get(), "_panelBattleInfo"));
        if (!panel.get()) return {};
        Root go(r, r.call(panel.get(), "get_gameObject"));
        if (!r.unbox<bool>(r.call(go.get(), "get_activeInHierarchy"))) return {};
        Root model(r, field(view.get(), "m_cacheModel"));
        const auto displayed = r.string(r.call(view.get(), "get_cacheStageId"));
        if (!model.get()) return displayed;
        const auto model_topic = text(model.get(), "topicId");
        if (!model_topic.empty() && model_topic != topic) return {};
        const auto id = text(model.get(), "focusStageId");
        if (id.empty()) return displayed;
        return displayed.empty() || displayed == id ? id : std::string{};
    }

    Run inventory() {
        Run run;
        Root player(r, r.singleton(r.find("Torappu", "PlayerData")));
        Root model(r, r.call(player.get(), "get_data"));
        Root current(r, field(field(model.get(), "rlv2"), "current"));
        Root game(r, field(current.get(), "game"));
        run.topic = text(game.get(), "theme");
        if (run.topic.empty()) return run;
        try { run.focus = focused_stage(run.topic); }
        catch (const std::exception& ex) { warn(run.warning, "自动识别节点不可用，可手选关卡"); }
        try { run.grade = r.get<int>(game.get(), "modeGrade"); }
        catch (const std::exception& ex) { warn(run.warning, "未读到难度"); }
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
            source(run, detail.get(), def.get(), id, r.get<int>(row, "layer"), nullptr);
        }); } catch (const std::exception& ex) { warn(run.warning, ex.what()); }
        try {
            Root chars(r, table("CharacterDB"));
            dictionary(field(field(current.get(), "troop"), "chars"), [&](void* row) {
                const auto id = text(row, "charId");
                if (id.empty()) return;
                add_operator(run, chars.get(), id);
                auto& op = run.roster.at(id);
                op.level = r.get<int>(row, "level");
                op.phase = r.get<int>(row, "evolvePhase");
                op.favor = r.get<int>(row, "favorPoint");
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
                    if (!op.id.empty()) out.units[op.id] = std::move(op);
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
            if (it != out.run.roster.end()) op.role.branch = it->second.role.branch;
        }
    }
    return out;
}

} // namespace ark::is_stats
