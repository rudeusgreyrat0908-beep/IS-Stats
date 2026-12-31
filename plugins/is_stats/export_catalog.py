"""Build the optional IS Stats numerical lookup table from a local ArkStudio installation."""
from collections import Counter
from pathlib import Path
import argparse
import json
import math

PROFESSIONS = {1: "warrior", 2: "sniper", 4: "tank", 8: "medic", 16: "support",
               32: "caster", 64: "special", 512: "pioneer"}
POSITIONS = {1: "melee", 2: "ranged", 3: "all"}
# Only simple, manually checked sustained skills. No automatic inference from an atk key.
SKILLS = {"skchr_angel_2", "skchr_angel_3", "skchr_svrash_3"}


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


def operators(chars, favor, skills):
    for frame in favor["favorFrames"]:
        yield "T", frame["level"], frame["data"]["battlePhase"]
    for key, op in chars.items():
        if not key.startswith("char_") or op["profession"] not in PROFESSIONS:
            continue
        trust = (op.get("favorKeyFrames") or [{}])[-1].get("data") or {}
        for phase, blocks in enumerate(op.get("phases") or []):
            frames = blocks.get("attributesKeyFrames") or []
            if not frames:
                continue
            lo, hi = frames[0]["data"], frames[-1]["data"]
            if not hi["atk"] or not hi["baseAttackTime"] or not hi["attackSpeed"]:
                continue
            yield ("O", key, op["name"], PROFESSIONS[op["profession"]],
                   POSITIONS.get(op["position"], ""), op.get("subProfessionId") or "",
                   phase, frames[-1]["level"], lo["atk"] or 0, hi["atk"],
                   hi["baseAttackTime"], hi["attackSpeed"], trust.get("atk") or 0,
                   trust.get("attackSpeed") or 0)
        for i, skill in enumerate(op.get("skills") or [], 1):
            sk = skill["skillId"]
            if sk not in SKILLS:
                continue
            for lvl, entry in enumerate(skills[sk]["levels"], 1):
                p = {x["key"]: x["value"] for x in entry["blackboard"]}
                yield ("K", key, i, entry["name"], lvl, p.get("atk", 0),
                       p.get("attack@atk_scale", 1), int(p.get("attack@times", 1)),
                       p.get("base_attack_time", 0), entry["duration"], entry["spData"]["spCost"])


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

        print("IS_STATS_V2", file=file)
        for row in operators(table("character_table"), table("favor_table"), table("skill_table")):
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
                                    ["enemyDbRefs", "waves", "runes"])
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
