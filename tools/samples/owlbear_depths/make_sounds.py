"""Owlbear Depths sounds: the steps, blows, pick-ups and stairs, the music of the depths and of the lair.

Owl Nest copies them in (`asset.copy_in`).
Run with ``poetry run python -m tools.samples.owlbear_depths.make_sounds <folder>``.
"""

from __future__ import annotations

import sys
from pathlib import Path

from tools.samples import synth

A2, C3, D3, E3, F3, G3, A3 = 110.0, 130.8, 146.8, 164.8, 174.6, 196.0, 220.0
C4, D4, E4, G4, A4 = 261.6, 293.7, 329.6, 392.0, 440.0
C5, E5, G5 = 523.3, 659.3, 784.0


def main(out: Path) -> None:
    sfx, music = out / "sfx", out / "music"
    synth.write(sfx / "step.wav", synth.noise(0.06, 60.0, 1, 0.85), 0.25)
    synth.write(
        sfx / "hit.wav",
        synth.mix((synth.noise(0.12, 30.0, 2, 0.5), 0.8), (synth.tone(0.1, lambda t: 220 - 600 * t, 30.0), 0.6)),
    )
    synth.write(sfx / "hurt.wav", synth.square(0.22, lambda t: 300 - 500 * t, 12.0, 0.3), 0.5)
    synth.write(sfx / "miss.wav", synth.noise(0.14, 24.0, 3, 0.2), 0.3)
    synth.write(
        sfx / "kill.wav",
        synth.mix((synth.noise(0.25, 14.0, 4, 0.7), 0.7), (synth.square(0.2, lambda t: 180 - 300 * t, 10.0), 0.5)),
    )
    synth.write(sfx / "gold.wav", synth.jingle([(E5, 1), (G5, 2)], 0.05), 0.5)
    synth.write(sfx / "item.wav", synth.jingle([(C5, 1), (E5, 1), (G5, 2)], 0.06), 0.5)
    synth.write(sfx / "drink.wav", synth.tone(0.3, lambda t: 300 + 500 * t, 8.0, harmonics=(1, 0.5)), 0.45)
    synth.write(sfx / "stairs.wav", synth.jingle([(G4, 1), (E4, 1), (C4, 1), (G3, 3)], 0.09), 0.55)
    synth.write(sfx / "click.wav", synth.tone(0.05, synth.constant(880.0), 60.0), 0.4)
    synth.write(sfx / "death.wav", synth.jingle([(E4, 2), (D4, 2), (C4, 2), (A3, 6)], 0.14), 0.55)
    synth.write(sfx / "victory.wav", synth.jingle([(C4, 1), (E4, 1), (G4, 1), (C5, 2), (G4, 1), (C5, 4)], 0.12), 0.6)
    synth.write(
        sfx / "roar.wav",
        synth.mix((synth.noise(0.9, 3.0, 5, 0.92), 0.9), (synth.tone(0.9, lambda t: 90 - 30 * t, 3.0), 0.7)),
        0.7,
    )
    depths = synth.mix(
        (synth.pad([[A2, C3, E3], [F3 / 2, A2, C3], [D3 / 2, F3 / 2, A2], [E3 / 2, G3 / 2, D3 / 2 * 1.5]], 32.0), 0.7),
        (synth.hum(32.0, 55.0, 7), 0.15),
        (synth.pulse([A3, F3, D3, E3], 32.0, 1.0, 5.0), 0.12),
    )
    synth.write(music / "depths.wav", synth.loop_seamless(synth.fade(depths, 0.5, 0.5)), 0.45)
    lair = synth.mix(
        (synth.pad([[A2, C3, E3], [A2, C3, F3], [G3 / 2, C3, E3], [A2, D3, F3]], 16.0, 1.996), 0.6),
        (synth.drums(16.0, 0.25, "k..sk.s.k..sk.ss", 9), 0.35),
        (synth.pulse([A2, A2, G3 / 2, A2], 16.0, 0.5, 8.0), 0.2),
    )
    synth.write(music / "lair.wav", synth.loop_seamless(synth.fade(lair, 0.2, 0.2)), 0.5)
    print("sounds in", out)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
