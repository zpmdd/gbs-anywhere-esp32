"""Offline SQLite fixtures for the read-only S31 receipt inspector."""
import sqlite3
import subprocess
import tempfile
from pathlib import Path

SCHEMA = """
CREATE TABLE grind_log (
 grind_id INTEGER PRIMARY KEY, grind_uuid TEXT, grind_date_time TEXT, recipe_index INTEGER,
 recipe_data_id INTEGER, grind_ddd INTEGER, grind_duration INTEGER, grind_duration_noload INTEGER,
 grind_weight INTEGER, grind_successfull INTEGER, grind_trigger_id INTEGER, recipe_gbs_enabled INTEGER,
 recipe_cpr_id INTEGER, grind_debug_data BLOB);
CREATE TABLE brew_events (
 brew_id INTEGER PRIMARY KEY, brew_uuid TEXT, brew_device_id TEXT, brew_group TEXT,
 brew_dose_index INTEGER, brew_dose_type_id INTEGER, brew_stop_target INTEGER, brew_validity INTEGER,
 brew_duration INTEGER, brew_volume INTEGER, brew_mass INTEGER, grind_id INTEGER);
CREATE TABLE recipe_entries (
 recipe_index INTEGER PRIMARY KEY, recipe_data_id INTEGER, recipe_active INTEGER,
 recipe_gbs_data BLOB, recipe_cpr_id INTEGER) WITHOUT ROWID;
"""
GRIND = b'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa'
BREW = 'bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb'
CASES = [
    'coarser', 'finer', 'unchanged',
    'DELETE FROM brew_events WHERE grind_id=1001',
    'UPDATE brew_events SET brew_validity=0 WHERE grind_id=1001',
    'UPDATE brew_events SET grind_id=1000 WHERE grind_id=1001',
    'UPDATE grind_log SET grind_successfull=0 WHERE grind_id=1001',
    'UPDATE grind_log SET recipe_gbs_enabled=0 WHERE grind_id=1001',
    'UPDATE grind_log SET grind_ddd=-1 WHERE grind_id=1001',
    'UPDATE recipe_entries SET recipe_data_id=4',
    'UPDATE recipe_entries SET recipe_cpr_id=9',
    'UPDATE recipe_entries SET recipe_active=0',
    "UPDATE recipe_entries SET recipe_gbs_data='{}'",
    "UPDATE recipe_entries SET recipe_gbs_data='{\"coursenessDeciMym\":-10}'",
    "UPDATE recipe_entries SET recipe_gbs_data='{\"coursenessDeciMym\":1.2}'",
    "INSERT INTO grind_log(grind_id,grind_uuid) VALUES(1002,'later')",
    'UPDATE grind_log SET grind_uuid=(SELECT grind_uuid FROM grind_log WHERE grind_id=1001) WHERE grind_id=1000',
    'UPDATE brew_events SET brew_uuid=(SELECT brew_uuid FROM brew_events WHERE grind_id=1001) WHERE grind_id=1000',
    """UPDATE recipe_entries SET recipe_gbs_data='{"coursenessDeciMym":1336,"coursenessDeciMym":1320}'""",
    'changed_schema',
]


def create(path, case):
    db = sqlite3.connect(path)
    db.execute('PRAGMA page_size=4096')
    db.executescript(SCHEMA.replace('grind_ddd', 'different') if case == 'changed_schema' else SCHEMA)
    db.executemany('INSERT INTO grind_log(grind_id,grind_uuid) VALUES(?,?)',
                   ((i, 'grind-' + str(i)) for i in range(1, 1001)))
    db.executemany('INSERT INTO brew_events(brew_id,brew_uuid,grind_id) VALUES(?,?,?)',
                   ((i, 'brew-' + str(i), i) for i in range(1, 1001)))
    db.execute('INSERT INTO grind_log VALUES(1001,?,NULL,2,3,1320,NULL,NULL,NULL,1,NULL,1,0,NULL)', (GRIND,))
    db.execute('INSERT INTO brew_events VALUES(1001,?,NULL,NULL,NULL,NULL,NULL,1,32157,0,19400,1001)', (BREW,))
    target = {'coarser': 1336, 'finer': 1281, 'unchanged': 1320}.get(case, 1336)
    db.execute('INSERT INTO recipe_entries VALUES(2,3,1,?,0)',
               (b'{"coursenessDeciMym":%d,"gbsMode":1}' % target,))
    if case not in ('coarser', 'finer', 'unchanged', 'changed_schema'):
        db.execute(case)
    db.commit()
    db.close()


with tempfile.TemporaryDirectory() as folder:
    paths = [Path(folder) / f'case-{i}.sqlite' for i in range(len(CASES))]
    for db_path, test_case in zip(paths, CASES):
        create(db_path, test_case)
    subprocess.run(['build-integrated-host/test_grind_adjustment', *paths], check=True)
