"""Verify a mounted or installed desktop app with its own FFmpeg runtime."""

import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "prototypes"))
from picture_seek import fixture


def run(command, *, env=None, expected_code=0):
    result = subprocess.run(command, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            encoding="utf-8", errors="replace", timeout=75, check=False)
    if result.returncode != expected_code:
        raise RuntimeError(f"{command[0]} exited {result.returncode}, expected {expected_code}\n{result.stdout}")
    return result.stdout


def verify(app, fixture_ffmpeg):
    version, digest = Path(__file__).with_name("ffmpeg-release.txt").read_text(encoding="utf-8").split()
    if not app.is_file():
        raise RuntimeError(f"Installed app is missing: {app}")
    if sys.platform == "darwin":
        contents = app.parent.parent
        runtime = contents / "Helpers" / "ffmpeg"
        notices = contents / "Resources" / "ThirdParty" / "FFmpeg"
    elif sys.platform == "win32":
        runtime = app.parent / "Tools" / "ffmpeg.exe"
        notices = app.parent / "ThirdParty" / "FFmpeg"
    else:
        raise RuntimeError("Run package verification on macOS or Windows.")

    if not runtime.is_file():
        raise RuntimeError(f"Bundled FFmpeg is missing: {runtime}")
    bravura_license = notices.parent / "Bravura-OFL.txt"
    if not bravura_license.is_file() or "SIL OPEN FONT LICENSE Version 1.1" not in bravura_license.read_text(encoding="utf-8"):
        raise RuntimeError(f"Missing or invalid Bravura license: {bravura_license}")
    for name in ("FFmpeg-build.txt", "COPYING.LGPLv2.1", "LICENSE.md", "build-ffmpeg.sh", "ffmpeg-release.txt"):
        if not (notices / name).is_file():
            raise RuntimeError(f"Missing FFmpeg notice or build file: {name}")
    archive = notices / f"ffmpeg-{version}.tar.xz"
    if hashlib.sha256(archive.read_bytes()).hexdigest() != digest:
        raise RuntimeError("The installed FFmpeg source archive does not match the pinned checksum.")

    env = os.environ.copy()
    env.pop("SESSION_DAW_FFMPEG", None)
    # Restrict executable lookup to system tools. The app must use its own helper.
    env["PATH"] = str(Path(os.environ["SystemRoot"]) / "System32") if sys.platform == "win32" else "/usr/bin:/bin"
    build = run([str(runtime), "-version"], env=env)
    license_text = run([str(runtime), "-L"], env=env)
    if not build.startswith(f"ffmpeg version {version}-session-daw ") or "Lesser General Public" not in license_text:
        raise RuntimeError(f"Unexpected bundled FFmpeg build:\n{build}\n{license_text}")
    if any(flag in build for flag in ("--enable-gpl", "--enable-version3", "--enable-nonfree", "--enable-libx264")):
        raise RuntimeError(f"Unexpected FFmpeg build option:\n{build}")

    def check_picture(clip, runtime_path, picture_env, expected):
        info = run([str(app), "--check-picture", str(clip)], env=picture_env)
        actual = next((line.removeprefix("FFmpeg: ") for line in info.splitlines()
                       if line.startswith("FFmpeg: ")), "")
        if not actual or Path(actual).resolve() != runtime_path.resolve() or expected not in info:
            raise RuntimeError(f"Picture verification failed for {clip.name}:\n{info}")
        print(info.strip())

    with tempfile.TemporaryDirectory(prefix="session-daw-package-") as tmp:
        folder = Path(tmp)
        for suffix, numerator, denominator, label in (
            ("mp4", 25, 1, "01:00:00:00"),
            ("mov", 30000, 1001, "01:00:58;00"),
        ):
            clip = folder / f"Fixture picture.{suffix}"
            fixture(str(fixture_ffmpeg), clip, numerator, denominator, label)
            expected = f"120 frames at {numerator}/{denominator} fps, start timecode {label}"
            check_picture(clip, runtime, env, expected)
        check_picture(clip, fixture_ffmpeg, {**env, "SESSION_DAW_FFMPEG": str(fixture_ffmpeg)}, expected)

    print(f"Verified installed FFmpeg {version}, corresponding source, licensing files and picture import.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path, help="Path to the installed Session DAW executable")
    parser.add_argument("--fixture-ffmpeg", required=True, type=Path, help="Development FFmpeg with libx264")
    args = parser.parse_args()
    verify(args.app.resolve(), args.fixture_ffmpeg.resolve())


if __name__ == "__main__":
    main()
