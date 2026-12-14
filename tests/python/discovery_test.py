import json
import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from xyce_studio.discovery import discovery_directory, list_records


class XyceStudioDiscoveryChecks(unittest.TestCase):

    def test_reads_the_valid_records_and_skips_the_bad_ones(self) -> None:
        # arrange: a directory holding two valid records and a malformed one
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "100.json").write_text(json.dumps({"protocol": 1, "endpoint": "http://127.0.0.1:1000", "token": "one", "pid": 100}), encoding="utf-8")
            Path(directory, "200.json").write_text(json.dumps({"protocol": 1, "endpoint": "http://127.0.0.1:2000", "token": "two", "pid": 200}), encoding="utf-8")
            Path(directory, "300.json").write_text("{not json", encoding="utf-8")
            # act: read the records
            records = list_records(Path(directory))
            # assert: only the two valid records survive
            self.assertEqual([record.pid for record in records], [100, 200])
            self.assertEqual([record.token for record in records], ["one", "two"])

    def test_skips_a_record_of_another_protocol(self) -> None:
        # arrange: a directory holding one record of another protocol
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "100.json").write_text(json.dumps({"protocol": 2, "endpoint": "http://127.0.0.1:1000", "token": "one", "pid": 100}), encoding="utf-8")
            # act: read the records
            records = list_records(Path(directory))
            # assert: the incompatible record is ignored
            self.assertEqual(records, [])

    def test_orders_the_records_by_modification_time(self) -> None:
        # arrange: an older wide pid and a newer narrow pid
        with tempfile.TemporaryDirectory() as directory:
            older = Path(directory, "1000.json")
            newer = Path(directory, "999.json")
            older.write_text(json.dumps({"protocol": 1, "endpoint": "http://127.0.0.1:1000", "token": "old", "pid": 1000}), encoding="utf-8")
            newer.write_text(json.dumps({"protocol": 1, "endpoint": "http://127.0.0.1:999", "token": "new", "pid": 999}), encoding="utf-8")
            os.utime(older, (1000.0, 1000.0))
            os.utime(newer, (2000.0, 2000.0))
            # act: read the records
            records = list_records(Path(directory))
            # assert: the newest record is last, whatever the pid width
            self.assertEqual([record.pid for record in records], [1000, 999])

    def test_the_discovery_directory_honors_the_override(self) -> None:
        # arrange: an explicit discovery root
        with patch.dict("os.environ", {"XYCE_STUDIO_IPC_DIR": "/tmp/xyce-studio-discovery"}):
            # act: resolve the directory
            directory = discovery_directory()
            # assert: the override wins
            self.assertEqual(directory, Path("/tmp/xyce-studio-discovery"))

    def test_a_missing_directory_holds_no_record(self) -> None:
        # arrange: a path the process never created
        with tempfile.TemporaryDirectory() as directory:
            # act: scan a child directory
            records = list_records(Path(directory, "missing"))
            # assert: the scan reports nothing
            self.assertEqual(records, [])
