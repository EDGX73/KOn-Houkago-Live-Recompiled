"""Report verified local boot evidence without overwriting the project's roadmap."""
import hashlib
import json
from pathlib import Path
import re


def record(root):
    analysis = root / "analysis"
    build = root / "build/native_full"
    report = json.loads((analysis / "native_boot_verification.json").read_text(encoding="utf-8"))
    with (build / "kon_boot_probe.exe").open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    if digest != report["executable_sha256"]:
        raise RuntimeError("Progress evidence belongs to an older executable")

    # PowerShell 5.1 can append UTF-16LE CTest output to an ASCII log.
    log = (build / "build_native.log").read_bytes().replace(b"\0", b"")
    results = re.findall(rb"(\d+)% tests passed(?:, (\d+) tests failed)? out of (\d+)", log)
    if not results or not report["bootstrap_checks_passed"]:
        raise RuntimeError("Missing complete build or bootstrap evidence")
    percent, failures, count = results[-1]
    if percent != b"100" or int(failures or 0) or not int(count):
        raise RuntimeError("Latest complete build did not pass; refusing to mark it verified")

    cases = [case for case in report["cases"] if case["bootstrap"]]
    if {case["language"] for case in cases} != {"ja", "en"}:
        raise RuntimeError("Missing JA/EN bootstrap evidence")
    buffers = {}
    for case in cases:
        output = (root / case["log"]).read_text(encoding="utf-8")
        samples = re.findall(r"HLE: AudioOutput[^\n]*source_nonzero_samples=(\d+)", output)
        buffers[case["language"]] = [int(n) for n in samples]

    audio_path = analysis / "native_audio_verification.json"
    audio = json.loads(audio_path.read_text(encoding="utf-8"))
    audio["original_output"] = {
        "checked_at": report["checked_at"],
        "executable_sha256": digest,
        "native_pcm_calls_verified": all(buffers.values()),
        "nonzero_samples_per_buffer": buffers,
        "music_auditioned": False,
        "logs": [case["log"] for case in cases],
    }
    audio_path.write_text(json.dumps(audio, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    print(f"Boot check {report['checked_at']} | SHA-256 {digest} | {int(count)} tests passed")
    for case in cases:
        lang = case["language"]
        print(f"{lang}: {case['stop']} | {len(buffers[lang])} PCM buffers | {case['log']}")
    print("This check covers startup only. Gameplay and audible synchronization require separate tests.")

    # Keep optional measurements tied to the exact executable that produced them.
    for name in ("native_vulkan_integration_verification", "native_song_stage_gpu_capture_en",
                 "native_performance_release_roi_20261005"):
        path = analysis / (name + ".json")
        if not path.is_file():
            continue
        data = json.loads(path.read_text(encoding="utf-8-sig"))
        run = data.get("game_run") or {}
        if run.get("executable_sha256") == digest:
            print(f"{name}: {run['actual_submissions']} submissions on {run['adapter']} | {run['stop']}")
        if data.get("executable_sha256") == digest and "cpu_reference" in data:
            print(f"{name}: {data['snapshot']['vertices']} vertices | {data['fps_observation']['fps']:.2f} FPS")
        candidates = [r for r in data.get("runs", []) if r["label"] == "candidate"]
        if data.get("comparison_completed") and candidates and all(r["executable_sha256"] == digest for r in candidates):
            print(f"{name}: paired FPS changes", *[f"{g:.1f}%" for g in data["paired_fps_gain_percent"]])


if __name__ == "__main__":
    record(Path(__file__).resolve().parents[1])
