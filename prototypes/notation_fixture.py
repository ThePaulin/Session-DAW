"""Write one original picture cue as a concert score and written B-flat part."""

import argparse
from pathlib import Path
import xml.etree.ElementTree as XML


CLARINET = ("C4", "R", "E4", "G4", "F4", "E4", "R", "C4")
CELLO = ("C3", "G2", "R", "D3", "F3", "R", "G2", "C3")
UP_MAJOR_SECOND = {"C": "D", "D": "E", "E": "F#", "F": "G", "G": "A"}


def element(parent, tag, value=None, **attributes):
    child = XML.SubElement(parent, tag, attributes)
    child.text = None if value is None else str(value)
    return child


def add_attributes(measure, written, clef):
    attributes = element(measure, "attributes")
    element(attributes, "divisions", 1)
    element(element(attributes, "key"), "fifths", 2 if written else 0)
    time = element(attributes, "time")
    element(time, "beats", 4)
    element(time, "beat-type", 4)
    sign = element(attributes, "clef")
    element(sign, "sign", clef)
    element(sign, "line", 2 if clef == "G" else 4)
    if written:
        transpose = element(attributes, "transpose")
        element(transpose, "diatonic", -1)
        element(transpose, "chromatic", -2)


def add_cue_markings(measure):
    direction = element(measure, "direction", placement="above")
    element(element(direction, "direction-type"), "rehearsal", "A")
    element(element(direction, "direction-type"), "words", "01:00:58;00")
    tempo = element(element(direction, "direction-type"), "metronome")
    element(tempo, "beat-unit", "quarter")
    element(tempo, "per-minute", 96)
    element(direction, "sound", tempo="96")


def add_note(measure, name, written, accented):
    note = element(measure, "note")
    if name == "R":
        element(note, "rest")
    else:
        pitch = element(note, "pitch")
        step = UP_MAJOR_SECOND[name[0]] if written else name[0]
        element(pitch, "step", step[0])
        if step.endswith("#"):
            element(pitch, "alter", 1)
        element(pitch, "octave", name[1])
    element(note, "duration", 1)
    element(note, "type", "quarter")
    if accented:
        element(element(element(note, "notations"), "articulations"), "staccato")


def write_cue(path, written):
    score = XML.Element("score-partwise", version="4.0")
    element(element(score, "work"), "work-title", "M0-01 Picture Cue")
    element(score, "movement-title", "B-flat Clarinet" if written else "Conductor Score (Concert Pitch)")
    parts = [("P1", "B-flat Clarinet", "G", CLARINET)]
    if not written:
        parts.append(("P2", "Cello", "F", CELLO))
    listing = element(score, "part-list")

    for part_id, instrument, _, _ in parts:
        entry = element(listing, "score-part", id=part_id)
        element(entry, "part-name", instrument)

    for part_id, _, clef, notes in parts:
        part = element(score, "part", id=part_id)
        for start in range(0, len(notes), 4):
            measure = element(part, "measure", number=str(start // 4 + 1))
            if start == 0:
                add_attributes(measure, written, clef)
                if part_id == "P1":
                    add_cue_markings(measure)
            for index, name in enumerate(notes[start:start + 4]):
                add_note(measure, name, written, accented=start == 0 and index == 0)
            if start + 4 == len(notes):
                barline = element(measure, "barline", location="right")
                element(barline, "bar-style", "light-heavy")

    XML.indent(score)
    XML.ElementTree(score).write(path, encoding="utf-8", xml_declaration=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output_directory", type=Path)
    args = parser.parse_args()
    args.output_directory.mkdir(parents=True, exist_ok=True)
    write_cue(args.output_directory / "conductor.musicxml", written=False)
    write_cue(args.output_directory / "clarinet.musicxml", written=True)


if __name__ == "__main__":
    main()
