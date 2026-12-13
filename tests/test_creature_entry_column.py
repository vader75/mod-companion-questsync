"""The `creature` table's template-entry column, which is not the same on every core.

This is here because of a live crash: the module joined `creature c ON c.id1 = ce.id`, which
is correct on an older AzerothCore and a hard error on this one, where the column is `id`.
A query error is not recoverable in this core - `DatabaseWorkerPool::Query` aborts the
process - so a wrong column name takes the whole realm down while somebody is playing
(`Unknown column 'c.id1' in 'on clause'`, then ABORT).

So: no query in the module may name that column directly. Ask information_schema once and
build the join from the answer.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "src" / "mod_companion_questsync.cpp").read_text(encoding="utf-8")


class CreatureEntryColumn(unittest.TestCase):
    def test_no_query_names_the_pooled_column_directly(self):
        # A literal `c.id1` in SQL is what crashed the realm; the probe is the only way in.
        offenders = [line for line in SOURCE.splitlines()
                     if re.search(r"c\.id1", line)
                     and not line.strip().startswith("//")          # the comment that explains it
                     and "CreatureEntryColumn" not in line]
        self.assertEqual(offenders, [], "SQL names c.id1 directly again")

    def test_the_probe_asks_the_schema_and_prefers_the_modern_column(self):
        probe = SOURCE.split("CreatureEntryColumn()", 1)[1]
        head = probe.split("Where a quest is handed in", 1)[0]
        self.assertIn("information_schema.columns", SOURCE.split("std::string const& CreatureEntryColumn()", 1)[1])
        self.assertIn("table_name = 'creature'", SOURCE)
        self.assertIn("column_name IN ('id', 'id1')", SOURCE)
        # 'id' wins when both exist: the file's own comment explains the ordering.
        self.assertIn("ORDER BY COLUMN_NAME = 'id' DESC", SOURCE)
        self.assertIn('return std::string("id");', SOURCE)

    def test_every_join_uses_the_probe(self):
        for join in ("JOIN creature c ON c.",
                     "JOIN creature_template ct ON ct.entry = c."):
            with self.subTest(join=join):
                uses = [line for line in SOURCE.splitlines() if join in line]
                self.assertTrue(uses, "join disappeared - check the module still looks spawns up")
                for line in uses:
                    self.assertIn("CreatureEntryColumn()", line)

    def test_the_probe_runs_once(self):
        # A static initialiser, not a per-query round trip: this sits in hot lookup paths.
        block = SOURCE.split("std::string const& CreatureEntryColumn()", 1)[1].split("return column;", 1)[0]
        self.assertIn("static std::string const column", block)


if __name__ == "__main__":
    unittest.main()
