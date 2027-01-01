"""Run with Python 3.10+ from the source checkout. No client or SDK needed."""
import sys
from pathlib import Path
import unittest
from collections import Counter

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "plugins" / "is_stats"))
from export_catalog import enemy, stage_enemies, description, skill_details, summons, extra_stats


def field(value, defined=True):
    return {"m_defined": defined, "m_value": value}


class CatalogTests(unittest.TestCase):
    def setUp(self):
        self.db = {"a": {0: {"name": field("A"), "levelType": field(1),
                             "attributes": {"maxHp": field(1000), "def": field(200)}},
                         1: {"attributes": {"maxHp": field(1200), "def": field(0, False)}}}}
        self.ref = {"useDb": True, "id": "a", "level": 1,
                    "overwrittenData": {"attributes": {"magicResistance": field(15)}}}
        self.doc = {"enemyDbRefs": [self.ref],
                    "runes": [{"difficultyMask": 2, "key": "enemy_attribute_mul",
                               "blackboard": [{"key": "max_hp", "value": 1.2},
                                              {"key": "enemy", "valueStr": "a|b"}]}],
                    "waves": [{"fragments": [{"actions": [
                        {"actionType": 0, "key": "a", "hiddenGroup": "optional"}]}]}]}

    def test_inherit_and_overwrite(self):
        self.assertEqual(enemy(self.db, self.ref), ("a", "A", 1, 1, 1200, 200, 15))
        self.ref["overwrittenData"]["attributes"]["def"] = field(0)
        self.assertEqual(enemy(self.db, self.ref)[5], 0)

    def test_hard_and_conditional(self):
        def preview(mask):
            return next(stage_enemies(self.doc, mask, self.db, Counter()))
        self.assertEqual(preview(1)[5:], (1200, 200, 15, 1))
        self.assertEqual(preview(2)[5:], (1440, 200, 15, 1))
        self.doc["runes"][0]["blackboard"][1]["valueStr"] = "aa|b"
        self.assertEqual(preview(2)[5], 1200)
        self.doc["waves"][0]["fragments"][0]["actions"].append({"actionType": 0, "key": "a"})
        self.assertEqual(preview(2)[-1], 2)
        self.doc["waves"] = []
        self.assertEqual(preview(1)[-1], 0)

    def test_branch_only(self):
        self.doc["waves"] = []
        self.doc["branches"] = {"optional": {"phases": [{"actions": [{"actionType": 0, "key": "a"}]}]}}
        self.assertEqual(next(stage_enemies(self.doc, 1, self.db, Counter()))[-1], 1)

    def test_skill_numbers(self):
        text = {"description": "<@ba.vup>{attack@times}</> hits at {atk:0%} DEF -{-def:0%}"}
        self.assertEqual(description(text, {"attack@times": 5, "atk": 1.1, "def": -.7}),
                         "5 hits at 110% DEF -70%")

    def test_multi_hit_and_unlock(self):
        skill = {"initialUnlockCond": {"phase": 2, "level": 1}}
        data = {"description": "攻击造成两次伤害，装有{attack@trigger_time}发弹药，每次攻击消耗2发"}
        self.assertEqual(skill_details(skill, data, {"attack@trigger_time": 32}), (2, 2, 1, 32, 2, 0))
        data = {"description": "攻击范围内至多攻击3名敌人，装有8发弹药"}
        self.assertEqual(skill_details({}, data, {"attack@trigger_time": 8, "attack@another_trigger_time": 20}),
                         (1, 0, 1, 8, 1, 20))
        self.assertEqual(skill_details({}, {"description": "攻击变为5连射"}, {})[0], 5)

    def test_panel_columns(self):
        first = {"maxHp": 700, "def": 78}
        last = {"maxHp": 1000, "def": 123, "magicResistance": 10, "blockCnt": 2}
        self.assertEqual(tuple(extra_stats(first, last, {"def": 20})),
                         (700, 1000, 0, 78, 123, 20, 0, 10, 0, 2))

    def test_token_slot_and_cap(self):
        talent = {"unlockCondition": {"phase": 0}, "requiredPotentialRank": 0,
                  "description": "可以使用5个召唤物（最多同时部署3个）",
                  "blackboard": [{"key": "cnt", "value": 5}]}
        op = {"subProfessionId": "summoner", "talents": [{"candidates": [talent]}],
              "displayTokenDict": {"token_default": {}}}
        data = {"atk": 420, "baseAttackTime": 1.5, "attackSpeed": 100, "maxHp": 1234}
        token = {"name": "测试单位", "position": 2, "description": "造成法术伤害",
                 "phases": [{"attributesKeyFrames": [{"level": 50, "data": data}]}]}
        result = list(summons("char_test", op, {"token_slot2": token}, 2,
                              {"overrideTokenKey": "token_slot2"}))
        self.assertEqual(len(result), 1)
        self.assertEqual(len(result[0]), 24)
        self.assertEqual(result[0][2:9], (2, 0, "token_slot2", "测试单位", "ranged", 3, 1))
        self.assertEqual(result[0][14:16], (1234, 1234))
        self.assertEqual(list(summons("char_test", op, {}, 1, {})), [])

    def test_missing_level(self):
        self.ref["level"] = 5
        issues = Counter()
        self.assertEqual(list(stage_enemies(self.doc, 1, self.db, issues)), [])
        self.assertEqual(sum(issues.values()), 1)


if __name__ == "__main__":
    unittest.main()
