#pragma once

#include "theory.h"

namespace ark::is_stats {

struct Panel {
    Catalog catalog;
    std::string selected, loaded, focus, topic, preset;
    std::uint32_t target = 0;
    int profession = 0, position = 0;
    bool filter_role = false, hidden = false;
    Group filter = Group::all;
    Kind kind = Kind::ordinary;
    Conditions triggers;
    std::optional<Operator> observed;
    bool follow = true, auto_grade = true, show_all = false, open_node = false;
    bool in_battle = false;
    int stage = -1, row = -1, grade = -1, floor = 0;
    bool auto_floor = true, edited = false;
    int potential = 1, module = -1, reference = -1;
    float extra_hp = 100;
    int phase = 0, level = 1, trust = 0;
    Scenario input;
    float defense = 0, resistance = 0, hp = 0;
    char relic_search[96]{}, enemy_search[96]{}, stage_search[96]{}, op_search[96]{};

    void draw(const Snapshot& data, bool test);
    void bonuses(const Run& run, const Operator* op);
    void damage(const Snapshot& data, const Operator* op);
    void enemies(const Snapshot& data);
    void nodes(const Snapshot& data);
    void sync(const Snapshot& data);
    void load_profile(const Profile& p);
    void choose_skill(const Skill& s);
    void choose_stage(int index);
    Enemy projected(const Run& run, int index) const;
};

} // namespace ark::is_stats
