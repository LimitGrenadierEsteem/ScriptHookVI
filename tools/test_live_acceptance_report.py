import unittest
from live_acceptance_report import summarize

class AcceptanceTests(unittest.TestCase):
    def setUp(self):
        self.manifest = {"pid": 42, "exit_code": 0x887A0005, "timed_out": False}
        self.log = "\n".join([
            "[42:7] Script Hook VI 0.5.7 initializing inside runtime",
            "[42:7] Script Hook VI 0.5.7 loaded",
            "[42:7] Script Hook initialization OK | Loaded: 0 | Rejected: 1 | Discovered: 1",
            "[42:7] Session health: first Hook Tick completed",
        ])
        self.stdout = ("Script Hook VI observation: build-report-match=true status=0\n"
                       "Script Hook VI observation: origin-frame=1 callbacks=1 completed=1")
    def test_activation_separate_from_device_failure(self):
        r = summarize(self.manifest, self.stdout, "failure_class=DEVICE_HUNG", self.log, "0.5.7")
        self.assertTrue(r["activation_pass"])
        self.assertFalse(r["session_completed"])
        self.assertFalse(r["native_gameplay_verified"])
        self.assertEqual(r["plugins"]["rejected"], 1)
    def test_old_log_rejected(self):
        self.assertFalse(summarize(self.manifest, self.stdout, "", self.log.replace("[42:", "[41:"), "0.5.7")["activation_pass"])
    def test_wrong_version_rejected(self):
        self.assertFalse(summarize(self.manifest, self.stdout, "", self.log, "0.5.6")["activation_pass"])
    def test_missing_tick_rejected(self):
        self.assertFalse(summarize(self.manifest, self.stdout.replace("completed=1","completed=0"), "", self.log, "0.5.7")["activation_pass"])
    def test_mismatch_rejected(self):
        self.assertFalse(summarize(self.manifest, self.stdout.replace("match=true","match=false"), "", self.log, "0.5.7")["activation_pass"])

if __name__ == "__main__":
    unittest.main()
