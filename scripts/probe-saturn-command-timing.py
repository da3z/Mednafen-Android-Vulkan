"""Diagnostic: preserve the old reset/power spacing, observe late acceptance."""
import importlib.util
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('runner', ROOT/'scripts/test-android-netplay.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)
wait = runner.AndroidClient.wait_movie_commands


def after_both(self, expected, timeout=30):
    if expected == [1]:
        print('Timing probe: do not wait between reset and power.', flush=True)
        return
    return wait(self, expected, timeout)


runner.AndroidClient.wait_movie_commands = after_both
sys.argv = [str(ROOT/'scripts/test-android-netplay.py'), '--module', 'ss', '--game',
            str(ROOT/'roms/Bulk Slash (English v1.001).cue'), '--server',
            'gs.emu-land.net', '--port', '4046', '--order', 'android-first', '--skip-push']
runner.main()
