"""Build the optional IS Stats numerical lookup table from a local ArkStudio installation."""
from collections import Counter
from pathlib import Path
import argparse
import json
import math
import re

PROFESSIONS = {1: "warrior", 2: "sniper", 4: "tank", 8: "medic", 16: "support",
               32: "caster", 64: "special", 512: "pioneer"}
POSITIONS = {1: "melee", 2: "ranged", 3: "all"}
# Only simple, manually checked sustained skills. No automatic inference from an atk key.
SKILLS = {"skchr_angel_2", "skchr_angel_3", "skchr_svrash_3",
          "skchr_surtr_2", "skchr_surtr_3", "skchr_huang_2"}


def official(layer, key):
    value = (layer or {}).get(key)
    if isinstance(value, dict):
        return value.get("m_value") if value.get("m_defined") else None
    return value


def enemy(db, ref):
    """Use level zero defaults, exact level overrides, then level-local overrides."""
    key, level = ref["id"], int(ref.get("level") or 0)
    fields = {}
    layers = []
    if ref.get("useDb"):
        levels = db.get(key, {})
        if level not in levels:
            raise KeyError(f"{key} level {level}")
        layers.append(levels.get(0))
        if level:
            layers.append(levels[level])
    layers.append(ref.get("overwrittenData"))
    for data in filter(None, layers):
        for k in ("name", "levelType", "maxHp", "def", "magicResistance"):
            val = official(data if k in ("name", "levelType") else data.get("attributes"), k)
            if val is not None:
                fields[k] = val
    return (key, fields.get("name") or key, level, fields.get("levelType", 0),
            fields["maxHp"], fields.get("def", 0), fields.get("magicResistance", 0))


def stage_enemies(doc, difficulty, db, problems):
    # Wave references can include random or hidden groups and dormant summons.
    kinds = {}
    for wave in doc.get("waves") or []:
        for fragment in wave.get("fragments") or []:
            for action in fragment.get("actions") or []:
                if action.get("actionType") != 0:
                    continue
                key = action.get("key")
                optional = any(action.get(k) for k in
                               ("randomSpawnGroupKey", "randomSpawnGroupPackKey", "hiddenGroup"))
                kinds[key] = max(kinds.get(key, 0), 1 if optional else 2)
    for branch in (doc.get("branches") or {}).values():
        for phase in branch.get("phases") or []:
            for action in phase.get("actions") or []:
                if action.get("actionType") == 0 and action.get("key"):
                    kinds.setdefault(action["key"], 1)
    for ref in doc.get("enemyDbRefs") or []:
        try:
            key, name, level, rank, hp, defense, mr = enemy(db, ref)
        except KeyError as err:
            problems[str(err)] += 1
            continue
        values = {"max_hp": hp, "def": defense, "magic_resistance": mr}
        for rune in doc.get("runes") or []:
            if not (rune["difficultyMask"] & difficulty):
                continue
            if rune["key"] not in ("enemy_attribute_mul", "enemy_attribute_add"):
                continue
            params = {p["key"]: p.get("valueStr") or p["value"] for p in rune.get("blackboard") or []}
            if "enemy" in params and key not in str(params["enemy"]).split("|"):
                continue
            if any(isinstance(v, str) for k, v in params.items() if k != "enemy"):
                continue
            for k in values.keys() & params.keys():
                val = round(params[k], 6)
                values[k] = values[k] * val if rune["key"].endswith("_mul") else values[k] + val
        if values["max_hp"] > 0:
            yield ("E", key, name, level, rank, *values.values(), kinds.get(key, 0))


def description(level, params):
    """Render the numeric placeholders in a local skill description for the reference panel."""
    def replace(match):
        key, _, fmt = match[1].partition(":")
        value = params.get(key.lstrip("-").lower())
        if value is None:
            return match[0]
        if key.startswith("-"):
            value = -value
        return f"{value * 100:.5g}%" if "%" in fmt else f"{value:.6g}"

    raw = re.sub(r"<(?:@|\$|/)[^>]*>", "", level.get("description") or "")
    result = re.sub(r"\{([^{}]+)\}", replace, raw.replace("\\n", " "))
    return result[:850] or "—"


def skill_details(skill, entry, p):
    """Keep unlock conditions and ammo separate from duration and ordinary hit count."""
    unlock = skill.get("initialUnlockCond") or {}
    text = description(entry, p)
    ammo = int(p.get("attack@trigger_time") or p.get("trigger_time") or 0) if "弹药" in text else 0
    cost = re.search(r"每次攻击消耗(\d+)发", text)
    pellets = re.search(r"攻击(?:变为|造成)([二两三四五六七八九]|\d+)(?:连射|次伤害|连击)", text)
    hits = int(p.get("attack@times") or p.get("times") or 1)
    if pellets:
        n = pellets[1]
        hits = int(n) if n.isdigit() else "一二三四五六七八九".index(n.replace("两", "二")) + 1
    return (max(1, hits), unlock.get("phase") or 0, unlock.get("level") or 1,
            max(0, ammo), int(cost[1]) if cost else 1,
            int(p.get("attack@another_trigger_time") or 0) if ammo else 0)


def extra_stats(lo, hi, trust):
    for key in ("maxHp", "def", "magicResistance"):
        yield from (lo.get(key) or 0, hi.get(key) or 0, trust.get(key) or 0)
    yield hi.get("blockCnt") or 0


def summons(key, op, chars, slot, skill):
    if op.get("subProfessionId") != "summoner":
        return
    tid = skill.get("overrideTokenKey") or next(iter(op.get("displayTokenDict") or {}), "")
    if tid not in chars:
        return
    token = chars[tid]
    # The number of cards held and the simultaneous deployment cap differ.
    for phase, part in enumerate(token["phases"]):
        frames = part["attributesKeyFrames"]
        lo, hi = frames[0]["data"], frames[-1]["data"]
        if not hi.get("baseAttackTime"):
            continue
        talent = [x for x in op["talents"][0]["candidates"]
                  if x["unlockCondition"]["phase"] <= phase and not x["requiredPotentialRank"]][-1]
        n = int(next(v["value"] for v in talent["blackboard"] if v["key"] == "cnt"))
        cap = re.search(r"最多同时部署(\d+)", talent["description"])
        if cap:
            n = min(n, int(cap[1]))
        yield ("U", key, slot, phase, tid, token["name"], POSITIONS.get(token["position"], "all"),
               n, int("法术" in (token.get("description") or "")), frames[-1]["level"],
               lo.get("atk") or 0, hi.get("atk") or 0, hi["baseAttackTime"], hi["attackSpeed"] or 100,
               *extra_stats(lo, hi, {}))


def operators(chars, favor, skills, equips=None, equip_info=None):
    modules = {}
    for mid, cfg in (equip_info or {}).get("equipDict", {}).items():
        for row in (equips or {}).get(mid, {}).get("phases") or []:
            attrs = {i["key"]: i["value"] for i in row.get("attributeBlackboard") or []}
            if not mid.startswith("uniequip_001_"):
                modules.setdefault(cfg.get("tmplId") or cfg["charId"], []).append(
                    (mid, row["equipLevel"], cfg.get("uniEquipName") or mid,
                     attrs.get("atk", 0), attrs.get("attack_speed", 0), cfg.get("unlockLevel") or 0,
                     attrs.get("max_hp", 0), attrs.get("def", 0), attrs.get("magic_resistance", 0),
                     (cfg.get("typeIcon") or "-").upper(), row.get("tokenAttributeBlackboard") or {}))
    for frame in favor["favorFrames"]:
        yield "T", frame["level"], frame["data"]["battlePhase"]
    for key, op in chars.items():
        if not key.startswith("char_") or op["profession"] not in PROFESSIONS:
            continue
        trust = (op.get("favorKeyFrames") or [{}])[-1].get("data") or {}
        present = False
        for phase, blocks in enumerate(op.get("phases") or []):
            frames = blocks.get("attributesKeyFrames") or []
            if not frames:
                continue
            lo, hi = frames[0]["data"], frames[-1]["data"]
            if not hi["atk"] or not hi["baseAttackTime"] or not hi["attackSpeed"]:
                continue
            present = True
            yield ("O", key, op["name"], PROFESSIONS[op["profession"]],
                   POSITIONS.get(op["position"], ""), op.get("subProfessionId") or "",
                   phase, frames[-1]["level"], lo["atk"] or 0, hi["atk"],
                   hi["baseAttackTime"], hi["attackSpeed"], trust.get("atk") or 0,
                   trust.get("attackSpeed") or 0, *extra_stats(lo, hi, trust))
        if not present:
            continue
        for potential, rank in enumerate(op.get("potentialRanks") or [], 2):
            attrs = (rank.get("buff") or {}).get("attributes") or {}
            flat = {i["attributeType"]: i["value"] for i in attrs.get("attributeModifiers") or []
                    if i["formulaItem"] == 0}
            if flat.keys() & {0, 1, 2, 3, 7}:
                yield "P", key, potential, *(flat.get(a, 0) for a in (1, 7, 0, 2, 3))
        for row in modules.get(key, []):
            yield "M", key, *row[:-1]
            if op.get("subProfessionId") == "summoner":
                for tid, data in row[-1].items():
                    attrs = {e["key"]: e["value"] for e in data or []}
                    yield ("J", key, tid, *(attrs.get(a, 0) for a in
                           ("atk", "attack_speed", "max_hp", "def", "magic_resistance", "max_deploy_count")))
        for i, skill in enumerate(op.get("skills") or [], 1):
            sk = skill["skillId"]
            if not sk or sk not in skills:
                continue
            yield from summons(key, op, chars, i, skill)
            simple = sk in SKILLS or sk.startswith(
                ("skcom_atk_up[", "skcom_quickattack[", "skcom_magic_rage["))
            for lvl, entry in enumerate(skills[sk]["levels"], 1):
                p = {x["key"].lower(): x["value"] for x in entry.get("blackboard") or [] if x.get("key")}
                sp = entry.get("spData") or {}
                yield ("R", key, i, lvl, entry.get("name") or sk, description(entry, p),
                       sp.get("spType") or 0, sp.get("spCost") or 0, sp.get("initSp") or 0,
                       entry.get("duration") or 0, p.get("atk") or 0, p.get("attack_speed") or 0,
                       p.get("base_attack_time") or 0, p.get("attack@atk_scale", p.get("atk_scale")) or 1,
                       *skill_details(skill, entry, p), *(p.get(name) or 0 for name in
                       ("chen3_s2[respawn_buff].atk", "projectile_min_atk_scale", "hp_ratio",
                        "attack@damage_scale", "interval", "def", "magic_resistance", "max_hp")))
                if not simple:
                    continue
                offset = p.get("base_attack_time", 0)
                if sk == "skchr_angel_3":
                    offset *= 2
                yield ("K", key, i, entry["name"], lvl, p.get("atk", 0),
                       p.get("attack@surtr_s_2[critical].atk_scale", p.get("attack@atk_scale", 1)),
                       int(p.get("attack@times", 1)),
                       offset, entry["duration"], entry["spData"]["spCost"],
                       entry["spData"].get("initSp") or 0, p.get("attack_speed", 0))


def export(path):
    from arkbattle.client_tables import open_client_objects, STATE, TableReader
    def table(name):
        return json.loads((STATE / "client_data" / (name + ".json")).read_bytes())

    db = {e["key"]: {row["level"]: row["enemyData"] for row in e["value"]}
          for e in table("enemy_database")["enemies"]}
    issues, totals = Counter(), Counter()
    temp = path.with_suffix(".tsv.tmp")
    path.parent.mkdir(parents=True, exist_ok=True)
    with open_client_objects(STATE) as (reader, index, objects), temp.open("w", encoding="utf8", newline="\n") as file:
        def parse(asset, cls, fields):
            raw = objects.text(index.asset(asset))
            parser = TableReader(memoryview(raw)[128:], reader.schema)
            return parser.object(parser.indirect(0), "Torappu." + cls, "level", set(fields))

        def write(row):
            def fmt(v):
                if isinstance(v, float):
                    if not math.isfinite(v):
                        raise ValueError("Invalid number")
                    return f"{v:.7g}"
                return str(v).replace("\n", " ").replace("\t", " ").replace("\r", " ")
            print("\t".join(map(fmt, row)), file=file)
            totals[row[0]] += 1

        print("IS_STATS_V5", file=file)
        for row in operators(table("character_table"), table("favor_table"), table("skill_table"),
                             table("battle_equip_table"), table("uniequip_table")):
            write(row)
        asset = index.connection.execute(
            "SELECT logical_name FROM assets WHERE logical_name LIKE 'gamedata/excel/roguelike_topic_table%' LIMIT 1"
        ).fetchone()[0]
        topics = parse(asset, "RoguelikeTopicTable", ["details"])["details"]
        for topic, detail in topics.items():
            for sid, stage in (detail.get("stages") or {}).items():
                levels = [stage.get("levelId"), *(stage.get("levelReplaceIds") or [])]
                for variant, level in enumerate(dict.fromkeys(levels)):
                    if not level:
                        continue
                    try:
                        doc = parse("gamedata/levels/" + level.lower(), "LevelData",
                                    ["enemyDbRefs", "waves", "branches", "runes"])
                    except (KeyError, FileNotFoundError):
                        issues[level] += 1
                        continue
                    rows = list(stage_enemies(doc, stage.get("difficulty") or 1, db, issues))
                    if rows:
                        write(("S", topic, sid, stage.get("name") or sid, level, variant,
                               stage.get("isElite") or 0, stage.get("isBoss") or 0))
                        for row in sorted(rows, key=lambda e: (-e[-1], -e[5])):
                            write(row)
                    else:
                        issues[sid] += 1
            print(topic, "cumulative", dict(totals), flush=True)
        if not totals["E"] or not totals["O"]:
            raise ValueError("No local stage or operator data")
        print("END", totals["S"], totals["E"], sep="\t", file=file)
    temp.replace(path)
    if issues:
        print("Unavailable entries", sum(issues.values()), issues.most_common(10))
    print(path, dict(totals))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    export(parser.parse_args().output.resolve())
