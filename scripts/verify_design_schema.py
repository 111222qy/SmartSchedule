"""Execute the v1 SQLite design in disposable databases; no application claims.

Run: py -3 scripts/verify_design_schema.py
Optional: --report docs/design-schema-results.txt
Requires Python with SQLite >= 3.37 (STRICT tables); standard library only.
"""

from __future__ import annotations

import argparse
from contextlib import closing
import io
from pathlib import Path
import sqlite3
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
SCHEMA = ROOT / "docs" / "sql" / "001_initial.sql"


class SchemaChecks(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory(prefix="smartschedule-design-")
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "schedule.db"
        self.db = self.connect()
        self.addCleanup(self.db.close)
        self.db.executescript(SCHEMA.read_text(encoding="utf-8"))
        self.db.executescript("""
            INSERT INTO semester_settings VALUES (1, '2026-08-31', 18, 14, 0);
            INSERT INTO semester_time_slots VALUES (1, 1, 1), (1, 1, 2);
            INSERT INTO teachers VALUES (1, 'T01', '教师甲');
            INSERT INTO student_groups VALUES (1, 'G01', '软件一班', 40);
            INSERT INTO classrooms VALUES (1, 'R01', 'A301', 50, 'general');
            INSERT INTO courses VALUES
                (1, 'C01', '数据结构', 1, 1, 4, 2, 'general', 1, 18, 'every');
        """)

    def connect(self) -> sqlite3.Connection:
        db = sqlite3.connect(self.path, isolation_level=None)
        db.execute("PRAGMA foreign_keys = ON")
        return db

    def add_entry(self) -> None:
        self.db.execute("INSERT INTO schedule_entries VALUES (1, 1, 1, 1, 1, 2)")

    def add_plan(self) -> None:
        # Minimal fixture payloads exercise SQL storage, not domain JSON validation.
        self.db.execute("""
            INSERT INTO schedule_plans
                (id, base_revision, result_status, termination_reason,
                 algorithm_version, context_json, request_json, result_json,
                 penalty, nodes_visited, elapsed_ms, complete_search, optimality_proven)
            VALUES (1, 0, 'complete', 'exhausted', 'design-fixture-v1',
                    '{}', '{}', '{}', 0, 10, 1, 1, 1)
        """)
        self.db.execute("""
            INSERT INTO schedule_plan_entries VALUES (1, 0, 1, 1, 2, 1, 2)
        """)

    def test_schema_integrity_and_version(self) -> None:
        tables = self.db.execute(
            "SELECT name FROM sqlite_schema WHERE type='table' AND name NOT LIKE 'sqlite_%'"
        ).fetchall()
        self.assertEqual(len(tables), 11)
        self.assertEqual(self.db.execute("PRAGMA user_version").fetchone()[0], 1)
        self.assertEqual(self.db.execute("PRAGMA integrity_check").fetchone()[0], "ok")
        self.assertEqual(self.db.execute("PRAGMA foreign_key_check").fetchall(), [])

    def test_file_persistence_after_reopen(self) -> None:
        self.add_entry()
        self.db.close()
        with closing(self.connect()) as reopened:
            self.assertEqual(reopened.execute("SELECT name FROM courses").fetchone()[0], "数据结构")
            self.assertEqual(reopened.execute("SELECT count(*) FROM schedule_entries").fetchone()[0], 1)

    def test_foreign_key_rejects_orphan_entry(self) -> None:
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("INSERT INTO schedule_entries VALUES (1, 999, 1, 1, 1, 2)")
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("INSERT INTO schedule_entries VALUES (1, 1, 999, 1, 1, 2)")

    def test_live_references_restrict_deletion(self) -> None:
        self.add_entry()
        for statement in (
            "DELETE FROM teachers WHERE id=1",
            "DELETE FROM student_groups WHERE id=1",
            "DELETE FROM classrooms WHERE id=1",
            "DELETE FROM courses WHERE id=1",
        ):
            with self.subTest(statement=statement), self.assertRaises(sqlite3.IntegrityError):
                self.db.execute(statement)

    def test_unique_codes_and_duplicate_entry(self) -> None:
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("INSERT INTO teachers VALUES (2, 'T01', '另一教师')")
        self.add_entry()
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("INSERT INTO schedule_entries VALUES (2, 1, 1, 1, 1, 2)")

    def test_row_boundaries_and_strict_integer_fields(self) -> None:
        invalid = (
            "UPDATE student_groups SET student_count=0 WHERE id=1",
            "UPDATE classrooms SET capacity=0 WHERE id=1",
            "UPDATE student_groups SET student_count=40.5 WHERE id=1",
            "UPDATE courses SET session_periods=3 WHERE id=1",
            "UPDATE courses SET week_from=19 WHERE id=1",
            "UPDATE courses SET week_rule='unknown' WHERE id=1",
            "INSERT INTO schedule_entries VALUES (1, 1, 1, 8, 1, 2)",
            "INSERT INTO schedule_entries VALUES (1, 1, 1, 1, 14, 2)",
            "INSERT INTO schedule_entries VALUES (1, 1, 1, 1, 1, 1.5)",
            "INSERT INTO teachers VALUES (2, '', '教师乙')",
            "INSERT INTO teachers VALUES (2, 'T02', NULL)",
        )
        for statement in invalid:
            with self.subTest(statement=statement), self.assertRaises(sqlite3.IntegrityError):
                self.db.execute(statement)

    def test_singleton_semester_and_allowed_slot_relation(self) -> None:
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("INSERT INTO semester_settings VALUES (2, '2026-08-31', 18, 14, 0)")
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("DELETE FROM semester_settings WHERE id=1")
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("INSERT INTO semester_time_slots VALUES (1, 1, 1)")

    def test_independent_same_name_courses_allowed(self) -> None:
        self.db.execute("""
            INSERT INTO courses VALUES
                (2, 'C02', '数据结构', 1, 1, 2, 2, 'general', 1, 18, 'odd')
        """)
        self.assertEqual(self.db.execute("SELECT count(*) FROM courses").fetchone()[0], 2)

    def test_resource_unavailability_cascades(self) -> None:
        self.db.execute("INSERT INTO teachers VALUES (2, 'T02', '教师乙')")
        self.db.execute("INSERT INTO classrooms VALUES (2, 'R02', 'B201', 30, 'lab')")
        self.db.execute("INSERT INTO teacher_unavailability VALUES (1, 2, 1, 1, 2, 1, 18, 'odd')")
        self.db.execute("INSERT INTO classroom_unavailability VALUES (1, 2, 2, 1, 2, 1, 18, 'even')")
        self.db.execute("DELETE FROM teachers WHERE id=2")
        self.db.execute("DELETE FROM classrooms WHERE id=2")
        self.assertEqual(self.db.execute("SELECT count(*) FROM teacher_unavailability").fetchone()[0], 0)
        self.assertEqual(self.db.execute("SELECT count(*) FROM classroom_unavailability").fetchone()[0], 0)

    def test_snapshot_history_survives_live_catalog_deletion(self) -> None:
        self.add_plan()
        self.db.execute("DELETE FROM courses WHERE id=1")
        self.db.execute("DELETE FROM classrooms WHERE id=1")
        self.assertEqual(self.db.execute("SELECT course_id FROM schedule_plan_entries").fetchone()[0], 1)
        self.assertEqual(self.db.execute("PRAGMA foreign_key_check").fetchall(), [])

    def test_plan_entry_cascade_and_unique_index(self) -> None:
        self.add_plan()
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("INSERT INTO schedule_plan_entries VALUES (1, 0, 1, 1, 3, 1, 2)")
        self.db.execute("DELETE FROM schedule_plans WHERE id=1")
        self.assertEqual(self.db.execute("SELECT count(*) FROM schedule_plan_entries").fetchone()[0], 0)

    def test_applied_plan_requires_complete_result_and_receipt_fields(self) -> None:
        self.add_plan()
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("UPDATE schedule_plans SET lifecycle='applied' WHERE id=1")
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("""
                UPDATE schedule_plans SET lifecycle='applied',
                    applied_at='2026-12-11T00:00:00Z' WHERE id=1
            """)
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("""
                UPDATE schedule_plans SET lifecycle='applied',
                    applied_at='2026-12-11T00:00:00Z', applied_revision=2 WHERE id=1
            """)
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("""
                UPDATE schedule_plans SET lifecycle='applied', result_status='partial',
                    applied_at='2026-12-11T00:00:00Z', applied_revision=1 WHERE id=1
            """)
        self.db.execute("""
            UPDATE schedule_plans SET lifecycle='applied',
                applied_at='2026-12-11T00:00:00Z', applied_revision=1 WHERE id=1
        """)
        self.assertEqual(self.db.execute("SELECT lifecycle FROM schedule_plans").fetchone()[0], "applied")

    def test_mid_transaction_error_rolls_back_rows_and_revision(self) -> None:
        self.db.execute("BEGIN IMMEDIATE")
        self.add_entry()
        self.db.execute("UPDATE semester_settings SET revision=revision+1 WHERE id=1")
        with self.assertRaises(sqlite3.IntegrityError):
            self.db.execute("INSERT INTO schedule_entries VALUES (2, 999, 1, 2, 1, 2)")
        self.db.rollback()
        self.assertEqual(self.db.execute("SELECT count(*) FROM schedule_entries").fetchone()[0], 0)
        self.assertEqual(self.db.execute("SELECT revision FROM semester_settings").fetchone()[0], 0)

    def test_ddl_rejects_second_initialization_without_data_loss(self) -> None:
        with self.assertRaises(sqlite3.OperationalError):
            self.db.executescript(SCHEMA.read_text(encoding="utf-8"))
        self.db.rollback()
        self.assertEqual(self.db.execute("SELECT name FROM courses").fetchone()[0], "数据结构")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if sqlite3.sqlite_version_info < (3, 37, 0):
        parser.error("SQLite >= 3.37 is required for STRICT tables")
    stream = io.StringIO()
    stream.write(f"Python {sys.version.split()[0]}; SQLite {sqlite3.sqlite_version}\n")
    stream.write("Scope: executable schema design only; not C++ application/agent tests.\n\n")
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(SchemaChecks)
    result = unittest.TextTestRunner(stream=stream, verbosity=2).run(suite)
    report = stream.getvalue()
    print(report, end="")
    if args.report:
        report_path = args.report if args.report.is_absolute() else ROOT / args.report
        report_path.write_text(report, encoding="utf-8")
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    raise SystemExit(main())
