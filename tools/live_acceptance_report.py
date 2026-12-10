"""Summarize bounded live acceptance evidence; never infer native ABI from ORIGIN."""
import argparse
import json
import re
from pathlib import Path


def summarize(manifest, stdout, stderr, hook_log, expected_version):
    pid = manifest["pid"]
    fresh = "\n".join(line for line in hook_log.splitlines()
                      if re.search(r"\[" + str(pid) + r":\d+\]", line))
    version = re.escape(expected_version)
    initialized = bool(re.search(r"Script Hook VI " + version + r" initializing\b", fresh))
    loaded = bool(re.search(r"Script Hook VI " + version + r" loaded\b", fresh))
    init_ok = initialized and loaded and "Script Hook initialization OK" in fresh
    observations = []
    for line in stdout.splitlines():
        if "Script Hook VI observation: origin-frame=" in line:
            observations.append({key: int(value) for key, value in
                                 re.findall(r"([a-z-]+)=(\d+)", line)})
    first = observations[0] if observations else {}
    report_match = "Script Hook VI observation: build-report-match=true status=0" in stdout
    tick = init_ok and "Session health: first Hook Tick completed" in fresh and first.get("completed", 0) > 0
    plugins = re.search(r"Script Hook initialization OK \| Loaded: (\d+) \| Rejected: (\d+) \| Discovered: (\d+)", fresh)
    failure = re.search(r"failure_class=([A-Z_]+)", stderr)
    timed_out = manifest.get("timed_out")
    exit_code = manifest.get("exit_code")
    return {
        "pid": pid,
        "expected_hook_version": expected_version,
        "hook_initialized": init_ok,
        "report_match": report_match,
        "origin_observed": init_ok and bool(first),
        "first_tick_completed": tick,
        "input_observed": init_ok and "first available input snapshot received" in fresh,
        "first_observation": first,
        "plugins": dict(zip(("loaded", "rejected", "discovered"), map(int, plugins.groups()))) if plugins else None,
        "activation_pass": init_ok and tick and report_match,
        "native_gameplay_verified": False,
        "process_exit_code": exit_code,
        "timed_out": timed_out,
        "failure_class": failure.group(1) if failure else None,
        "session_completed": exit_code == 0 and timed_out is False and failure is None,
        "deployment_restored": manifest.get("deployment_restored"),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--version", required=True)
    args = parser.parse_args()
    def read(name):
        return (args.directory / name).read_text(encoding="utf-8", errors="replace")
    report = summarize(json.loads(read("manifest.json")), read("stdout.log"),
                       read("stderr.log"), read("observed-hook.log"), args.version)
    print(json.dumps(report, indent=2))
    return 0 if report["activation_pass"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
