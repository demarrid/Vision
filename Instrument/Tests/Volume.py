"""Check the real-time output path without opening a sound device."""
from pathlib import Path
import subprocess
import tempfile
import time
import wave

import numpy as np


def peak(gain, command):
    host = Path(__file__).resolve().parents[1] / "Bin/PianoHost.exe"
    with tempfile.TemporaryDirectory() as folder:
        target = Path(folder) / "capture.wav"
        with subprocess.Popen([host, "--capture", target], stdin=subprocess.PIPE, text=True) as proc:
            try:
                proc.stdin.write(f"M {gain}\n")
                proc.stdin.flush()
                for _ in range(400):
                    if target.exists() and target.stat().st_size > 48000:
                        break
                    time.sleep(.025)
                else:
                    raise TimeoutError("No captured audio")
                proc.stdin.write(command + "\n")
                proc.stdin.flush()
                time.sleep(.5)
            finally:
                proc.communicate("-1 0\n", timeout=10)
            assert proc.returncode == 0
        with wave.open(str(target)) as wav:
            assert wav.getsampwidth() == 3
            data = np.frombuffer(wav.readframes(wav.getnframes()), dtype=np.uint8)
            samples = data.reshape(-1, 3).astype(np.int32) @ [1, 256, 65536]
            return abs((samples ^ 8388608) - 8388608).max() / 8388608


if __name__ == "__main__":
    for event in ("click", "60 110"):
        mute, quiet, full = [peak(level, event) for level in (0, .25, 1)]
        print(event, mute, quiet, full)
        assert mute < 1e-6 and 0 < full <= .891 and .24 < quiet / full < .26

    # This chord exceeds unity before master gain. A pre-master limiter
    # would pin its peak to .225 at quarter volume.
    chord = "S 0.05\n" + "\n".join(f"E 0 144 {key} 127" for key in
                                   (36, 43, 48, 52, 55, 60, 64, 67, 72, 76))
    quiet, full = [peak(level, chord) for level in (.25, 1)]
    print("fortissimo chord", quiet, full)
    assert .25 < quiet < .85 and .85 <= full <= .891

    # New unpitched feedback gestures must be quiet, and the old click is still an alias.
    middle = peak(1, "60 64")
    assert middle > 0
    for kind in range(1, 7):
        full = peak(1, f"U {kind}")
        db = 20 * np.log10(full / middle)
        print(f"UI sound {kind}: {db:.2f} dB relative to C4/64")
        assert 0 < full and db <= -18
    assert peak(1, "U 0") < 1e-6