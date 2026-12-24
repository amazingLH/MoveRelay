"""Isolated startup tests. No live containers or credentials required."""
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import local_service as service


class Startup(unittest.TestCase):
    def test_diagnostics_filter_and_percentile(self):
        import tempfile, datetime, json, io
        now = datetime.datetime.now(datetime.timezone.utc).isoformat()
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            path = folder / "http-12345.jsonl.1"
            path.write_text("broken\n" + "\n".join(json.dumps(dict(
                requestId=f"{i:08x}", elapsedMs=i, route="slots", utc=now,
                status=503 if i==20 else 200)) for i in range(1,21)))
            (folder / "http-user.jsonl").write_text("private")
            self.assertEqual(service.log_files(folder), [path])
            with patch("sys.stdout", new=io.StringIO()) as output:
                service.recent_report(folder)
                self.assertIn("19 ms", output.getvalue())
                self.assertIn("503", output.getvalue())
            with patch("sys.stdout", new=io.StringIO()) as output:
                service.recent_report(folder, "00000001")
                self.assertIn("00000001", output.getvalue())
                self.assertNotIn("503", output.getvalue())

    def test_running_stack_untouched(self):
        with patch.object(service, "listening", return_value=True), patch.object(service, "run") as run:
            service.ensure_services()
            run.assert_not_called()

    def test_optional_failure_does_not_block_search(self):
        with patch.object(service, "listening", side_effect=lambda port: port == 18766), \
                patch.object(service, "run", side_effect=[OSError(), None]) as run, \
                patch.object(service, "report") as report:
            service.ensure_services()
            self.assertEqual([c.args[-1] for c in run.call_args_list], ["redis", "search-api"])
            report.assert_called_once_with("degraded", service="redis")

    def test_database_failure_stops_startup(self):
        with patch.object(service, "listening", return_value=False), \
                patch.object(service, "run", side_effect=OSError()) as run:
            with self.assertRaises(OSError):
                service.ensure_services()
            self.assertEqual(run.call_args.args[-1], "knowledge-db")

    def test_empty_guide_is_unhealthy(self):
        with patch.object(service, "listening", return_value=True), \
                patch.object(service.sp, "check_output", side_effect=[b"db", b"1", b"redis", b"PONG"]), \
                patch.object(service.urllib.request, "build_opener"), \
                patch.object(service.json, "load", return_value={"encoder": "bge", "entries": 0}), \
                patch.object(service, "report") as report:
            self.assertEqual(service.diagnostics(), 1)
            self.assertEqual(report.call_args.kwargs, {"knowledge-db": True, "redis": True, "search-api": False})


if __name__ == "__main__":
    unittest.main()
