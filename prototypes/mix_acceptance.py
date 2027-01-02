"""Run the desktop mix gate with a generated picture and two third-party VST3s."""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from picture_seek import fixture


PLUGINS = {
    "darwin": (
        (
            "open-reverb/releases/download/v0.7.1/open-reverb-plugins-macos-universal.zip",
            "df5210fd7e28394599764ccb797fb82d9470c32fde3811cc6b8d33e60710018a",
        ),
        (
            "open-plugins/releases/download/open-utility/v0.7.0/open-utility-plugins-macos-universal.zip",
            "ef3d5f416482b183ee450c29fc46e7e65dc27443756d1cbac5b1d686d8a6f685",
        ),
    ),
    "win32": (
        (
            "open-reverb/releases/download/v0.7.1/open-reverb-plugins-windows.zip",
            "3c87868e69da45a2890febbccd52e18ee7cf400e4d64b20e713d24410aa0e789",
        ),
        (
            "open-plugins/releases/download/open-utility/v0.7.0/open-utility-plugins-windows.zip",
            "729ef917ae769378aec75fc8670a971d4e952e347b23eeb96493f1cdfa8512c9",
        ),
    ),
}


def plugin_bundle(directory, release_path, checksum):
    url = "https://github.com/hamelatoire-plugins/" + release_path
    archive = directory / release_path.rsplit("/", 1)[1]
    if not archive.is_file():
        download = archive.with_suffix(".part")
        subprocess.run(
            ["curl", "--fail", "--silent", "--show-error", "--location", "--retry", "2",
             "--max-time", "60", "--output", download, url],
            check=True,
        )
        if hashlib.sha256(download.read_bytes()).hexdigest() != checksum:
            raise ValueError(f"Checksum mismatch for {url}")
        download.replace(archive)
    elif hashlib.sha256(archive.read_bytes()).hexdigest() != checksum:
        raise ValueError(f"Checksum mismatch for {archive}")

    extracted = directory / archive.stem
    extracted.mkdir(exist_ok=True)
    subprocess.run(["cmake", "-E", "tar", "xf", archive], cwd=extracted, check=True)
    bundles = sorted(path for path in extracted.rglob("*.vst3")
                     if not any(parent.suffix == ".vst3" for parent in path.relative_to(extracted).parents))
    if len(bundles) != 1:
        raise ValueError(f"Expected one VST3 bundle in {archive.name}, found {len(bundles)}")
    return bundles[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("instrument", type=Path)
    parser.add_argument("effect", type=Path)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    if sys.platform not in PLUGINS:
        parser.error("The native mix acceptance runner requires macOS or Windows.")
    ffmpeg = shutil.which(os.environ.get("SESSION_DAW_FFMPEG", "ffmpeg"))
    if not ffmpeg:
        parser.error("Set SESSION_DAW_FFMPEG to an FFmpeg executable with libx264.")

    artifacts = args.artifacts.resolve()
    artifacts.mkdir(parents=True, exist_ok=True)
    dependencies = artifacts.with_name(artifacts.name + "-dependencies")
    dependencies.mkdir(exist_ok=True)
    reverb, utility = [plugin_bundle(dependencies, path, digest) for path, digest in PLUGINS[sys.platform]]
    picture = artifacts / "Night Crossing.mov"
    fixture(ffmpeg, picture, 24, 1, "01:00:00:00")
    return subprocess.run(
        [args.app.resolve(), "--verify-milestone-6", args.instrument.resolve(), args.effect.resolve(),
         "--picture", picture, "--reverb", reverb, "--additional-effect", utility, "--artifacts", artifacts],
        env=dict(os.environ, SESSION_DAW_FFMPEG=ffmpeg),
        timeout=120,
    ).returncode


if __name__ == "__main__":
    raise SystemExit(main())
