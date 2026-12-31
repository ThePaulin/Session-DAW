"""Run the desktop picture acceptance tests with numbered H.264 clips."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from picture_seek import RATES, ffmpeg, fixture


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("instrument", type=Path)
    parser.add_argument("--artifacts", type=Path)
    parser.add_argument("--configuration", default="Release")
    args = parser.parse_args()
    runtime = os.environ.get("SESSION_DAW_FFMPEG")
    executable = os.environ.get("SESSION_DAW_FIXTURE_FFMPEG") or runtime or shutil.which("ffmpeg")
    if not executable:
        executable = next((str(p) for p in map(Path, ("/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg"))
                           if p.is_file()), None)
    if not executable:
        print("Picture acceptance needs FFmpeg with libx264. Set SESSION_DAW_FIXTURE_FFMPEG to its executable.")
        return 77

    with tempfile.TemporaryDirectory(prefix="session-daw-picture-") as tmp:
        root = Path(tmp)
        for numerator, denominator, code, _, _ in RATES:
            suffix = "mp4" if numerator == 25 else "mov"
            fixture(executable, root / f"frames-{numerator}-{denominator}.{suffix}",
                    numerator, denominator, code)
        fixture(executable, root / "long-gop.mov", 24, 1, "23:59:58:00", gop=120)
        ffmpeg(executable, "-copyts", "-itsoffset", "3.25", "-i", str(root / "frames-24000-1001.mov"),
               "-map", "0:v:0", "-c:v", "copy", "-video_track_timescale", "90000", str(root / "shifted.mp4"))
        ffmpeg(executable, "-i", str(root / "long-gop.mov"),
               "-vf", r"select=not(eq(n\,37))", "-fps_mode", "passthrough",
               "-c:v", "libx264", "-video_track_timescale", "24",
               str(root / "variable.mov"))
        command = [str(args.app.resolve()), "--verify-milestone-3", "--clips", str(root),
                   "--instrument", str(args.instrument.resolve())]
        if args.configuration.lower() == "release":
            command.append("--require-seek-budget")
        if args.artifacts:
            command += ["--artifacts", str(args.artifacts.resolve())]
        result = subprocess.run(command, env={**os.environ, "SESSION_DAW_FFMPEG": runtime or executable},
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                encoding="utf-8", errors="replace", check=False, timeout=110)
        print(result.stdout, end="")
        return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
