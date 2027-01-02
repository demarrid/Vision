"""Every test that needs no Unreal, no graphics card and no private file. GitHub and Release.ps1 both run this.
python Tools/Release/run_tests.py"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TESTS = ['Tools/SongToPiano/test_theory_check.py', 'Tools/Release/test_release.py', 'Tools/Performance/test_strokes.py', 'Tools/Performance/test_piano.py', 'Tools/Performance/test_harmony.py', *(f'Tools/PdfScores/Reader/test_{name}.py' for name in
         ('severe_timing', 'context', 'round7', 'yardstick', 'round6', 'round5_interpretation', 'staff_alias', 'geometry_round5', 'severity', 'detector_collision', 'structural4', 'ambiguity', 'nbest', 'joint_candidates', 'curve_competition', 'calibration', 'beam_groups', 'clock', 'clutter', 'engraving', 'exact_bars', 'twins', 'census', 'pdfpages', 'reader', 'score_pdf', 'sheet_appearance', 'signs', 'soundness', 'theory_repair', 'cadences'))]


def run(test):
    done = subprocess.run([sys.executable, '-m', 'unittest', Path(test).stem], cwd=ROOT/Path(test).parent, capture_output=True, text=True, env={**os.environ, 'PYTHONUTF8': '1'})
    return test, done.returncode, done.stderr


if __name__ == '__main__':
    # The search of the accurate PDF reader is C++. A fresh copy of the repository has not built it yet.
    subprocess.run([sys.executable, 'build_clock.py'], cwd=ROOT/'Tools/PdfScores/Reader', check=True)
    # Both the strokes and harmony suites execute the same performer binary. Build it once before parallel tests;
    # on Windows a concurrent linker cannot replace an executable that another suite is already running.
    subprocess.run([sys.executable, 'build.py'], cwd=ROOT/'Tools/Performance', check=True)
    (ROOT/'Saved/Omr/regression').mkdir(parents=True, exist_ok=True)
    failed = 0
    with ThreadPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
        for test, code, said in pool.map(run, TESTS):
            tail = said.strip().splitlines()[-1] if said.strip() else ''
            print(f'{"ok  " if not code else "FAIL"} {test}  {tail}', flush=True)
            if code:
                failed += 1
                print(said)
    sys.exit(1 if failed else 0)
