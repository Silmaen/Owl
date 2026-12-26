"""Diamond Isle sounds: block and interface effects, the day and night music, written into a folder.

Owl Nest copies them in (`asset.copy_in`).
Run with ``poetry run python -m tools.samples.diamond_isle.make_sounds <folder>``.
"""

from __future__ import annotations

import sys
from pathlib import Path

from tools.samples import synth

C3, E3, G3, A3 = 130.8, 164.8, 196.0, 220.0
C4, D4, E4, G4 = 261.6, 293.7, 329.6, 392.0
C5, E5, G5 = 523.3, 659.3, 784.0


def main(out: Path) -> None:
    sfx, music = out / "sfx", out / "music"
    synth.write(
        sfx / "break.wav",
        synth.mix((synth.noise(0.16, 26.0, 3, 0.55), 0.8), (synth.tone(0.14, lambda t: 140 - 300 * t, 24.0), 0.6)),
    )
    synth.write(
        sfx / "place.wav",
        synth.mix(
            (synth.noise(0.08, 48.0, 5, 0.75), 0.5),
            (synth.tone(0.1, synth.constant(180.0), 40.0, harmonics=(1, 0.4)), 0.8),
        ),
    )
    synth.write(sfx / "craft.wav", synth.jingle([(G4, 1), (C5, 1), (E5, 2)], 0.07), 0.55)
    synth.write(sfx / "gem.wav", synth.jingle([(E5, 1), (G5, 1), (E5 * 2, 3)], 0.06), 0.6)
    synth.write(sfx / "click.wav", synth.tone(0.05, synth.constant(880.0), 60.0), 0.45)
    synth.write(sfx / "victory.wav", synth.jingle([(C4, 1), (E4, 1), (G4, 1), (C5, 2), (G4, 1), (C5, 4)], 0.12), 0.6)
    day = synth.mix(
        (
            synth.pad(
                [
                    [C3, E3, G3, C4],
                    [A3 / 2, C3, E3, A3],
                    [D4 / 2, A3 / 2, D4 / 2 * 1.5, D4],
                    [G3 / 2, D4 / 2, G3, G4 / 2],
                ],
                24.0,
            ),
            0.7,
        ),
        (synth.pulse([C4, A3, D4, G3], 24.0, 0.5, 7.0), 0.18),
    )
    synth.write(music / "day.wav", synth.loop_seamless(synth.fade(day, 0.5, 0.5)), 0.45)
    night = synth.mix(
        (
            synth.pad(
                [[A3 / 2, C3, E3], [E3 / 2, G3 / 2, C3], [D4 / 4, A3 / 2, D4 / 2], [E3 / 2, A3 / 2, C3]], 28.0, 2.001
            ),
            0.8,
        ),
        (synth.hum(28.0, 55.0, 9), 0.12),
    )
    synth.write(music / "night.wav", synth.loop_seamless(synth.fade(night, 0.5, 0.5)), 0.4)
    print("sounds in", out)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
