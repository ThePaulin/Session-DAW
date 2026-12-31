"""Generate numbered H.264 fixtures and verify timestamp-based frame seeks."""

import argparse
import json
import math
from pathlib import Path
import statistics
import subprocess
import time


WIDTH, HEIGHT = 320, 180
PICTURE_WIDTH, PICTURE_HEIGHT = 1920, 1080
FRAME_COUNT = 120
CHECK_ORDER = (0, 58, 12, 119, 11, 60, 1, 118, 13, 57, 0, 119)
RATES = (
    (24, 1, "01:00:00:00", "01:00:02:12", 60),
    (25, 1, "01:00:00:00", "01:00:02:10", 60),
    (24000, 1001, "01:00:00:00", "01:00:02:12", 60),
    (30000, 1001, "01:00:58;00", "01:01:00;02", 60),
)


def ffmpeg(executable, *arguments, frames=None, log_level="error"):
    result = subprocess.run(
        [executable, "-hide_banner", "-loglevel", log_level, *arguments],
        input=frames if frames is not None else b"",
        capture_output=True,
        check=False,
        timeout=30,
    )
    if result.returncode:
        raise RuntimeError(result.stderr.decode(errors="replace"))
    return result


def fixture_frames():
    """Encode the frame number as eight grayscale bands in the picture."""
    band_width = WIDTH // 8
    for index in range(FRAME_COUNT):
        row = b"".join(bytes([235 if index & (1 << bit) else 16]) * band_width
                       for bit in range(8))
        yield row * HEIGHT


def fixture(executable, path, numerator, denominator, start_timecode, gop=12):
    ffmpeg(
        executable, "-y", "-f", "rawvideo", "-pixel_format", "gray",
        "-video_size", f"{WIDTH}x{HEIGHT}", "-framerate", f"{numerator}/{denominator}",
        "-i", "pipe:0", "-vf", f"scale={PICTURE_WIDTH}:{PICTURE_HEIGHT}:flags=neighbor",
        "-c:v", "libx264", "-pix_fmt", "yuv420p", "-g", str(gop),
        "-bf", "2", "-sc_threshold", "0", "-video_track_timescale", str(numerator),
        "-timecode", start_timecode, str(path), frames=b"".join(fixture_frames()),
    )


def seek(executable, path, index, numerator, denominator):
    # Seek to a whole second before the target, then select its integer PTS.
    timestamp = index * denominator
    coarse_seconds = max(0, timestamp // numerator - 1)
    result = ffmpeg(
        executable, "-copyts", "-ss", str(coarse_seconds), "-i", str(path),
        "-map", "0:v:0", "-vf", f"select=eq(pts\\,{timestamp}),scale={WIDTH}:{HEIGHT}:flags=area",
        "-fps_mode", "passthrough", "-frames:v", "1", "-threads:v", "1",
        "-pix_fmt", "gray", "-f", "rawvideo", "pipe:1",
    ).stdout
    if len(result) != WIDTH * HEIGHT:
        raise ValueError(f"No decoded picture at PTS {timestamp} in {path.name}")

    band_width = WIDTH // 8
    row_start = WIDTH * (HEIGHT // 2)
    return sum((result[row_start + bit * band_width + band_width // 2] > 127) << bit
               for bit in range(8))


def timecode_frame(label, numerator, denominator):
    hours, minutes, seconds, frame = map(int, label.replace(";", ":").split(":"))
    nominal = round(numerator / denominator)
    if not (0 <= hours < 24 and 0 <= minutes < 60 and 0 <= seconds < 60 and 0 <= frame < nominal):
        raise ValueError(f"Invalid timecode label {label}")
    minutes_from_midnight = hours * 60 + minutes
    frame_number = (minutes_from_midnight * 60 + seconds) * nominal + frame
    if ";" not in label:
        return frame_number
    if (numerator, denominator) != (30000, 1001) or (minutes % 10 and seconds == 0 and frame < 2):
        raise ValueError(f"Invalid drop-frame label {label}")
    return frame_number - 2 * (minutes_from_midnight - minutes_from_midnight // 10)


def benchmark(executable, directory, numerator, denominator, timecode, requested_label, expected_index):
    path = directory / f"frames-{numerator}-{denominator}.mov"
    fixture(executable, path, numerator, denominator, timecode)
    metadata = ffmpeg(
        executable, "-i", str(path), "-map", "0:v:0", "-frames:v", "1",
        "-f", "null", "-", log_level="info",
    ).stderr.decode(errors="replace")
    if not any(line.strip().startswith("timecode") and line.endswith(timecode)
               for line in metadata.splitlines()):
        raise ValueError(f"Fixture {path.name} lost its start timecode {timecode}")

    labeled_index = (timecode_frame(requested_label, numerator, denominator)
                     - timecode_frame(timecode, numerator, denominator))
    if labeled_index != expected_index:
        raise ValueError(f"Timecode {requested_label} mapped to frame {labeled_index}, expected {expected_index}")

    durations = []
    for index in (*CHECK_ORDER, labeled_index):
        started = time.perf_counter()
        decoded = seek(executable, path, index, numerator, denominator)
        durations.append((time.perf_counter() - started) * 1000)
        if decoded != index:
            raise ValueError(f"{path.name}: requested frame {index}, decoded {decoded}")

    return {
        "rate": f"{numerator}/{denominator}",
        "resolution": f"{PICTURE_WIDTH}x{PICTURE_HEIGHT}",
        "start_timecode": timecode,
        "requested_timecode": requested_label,
        "decoded_timecode_frame": labeled_index,
        "seeks": len(durations),
        "maximum_frame_error": 0,
        "median_ms": round(statistics.median(durations), 2),
        "p95_ms": round(sorted(durations)[math.ceil(0.95 * len(durations)) - 1], 2),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("output_directory", type=Path)
    args = parser.parse_args()
    args.output_directory.mkdir(parents=True, exist_ok=True)
    results = [benchmark(args.ffmpeg, args.output_directory, *rate) for rate in RATES]
    report = json.dumps(results, indent=2) + "\n"
    (args.output_directory / "picture-results.json").write_text(report, encoding="utf-8")
    print(report, end="")


if __name__ == "__main__":
    main()
