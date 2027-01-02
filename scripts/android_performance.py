"""Read-only CPU/thread telemetry for Android runs; raw evidence stays local."""
import collections
import json
from pathlib import Path
import threading
import time


class AndroidPerformanceMonitor:
    def __init__(self, adb, package, output):
        self.adb, self.package, self.output = adb, package, Path(output)
        self.event = threading.Event()
        self.thread = None
        self.samples = []
        self.errors = []

    def start(self):
        self.output.mkdir(parents=True, exist_ok=True)
        self.pid = self.adb.shell('pidof', self.package).decode().strip()
        if not self.pid.isdigit():
            raise RuntimeError('Performance monitor: expected one running app process')
        self.started = time.monotonic()
        self.audio('before')
        self.thread = threading.Thread(target=self.sample, daemon=True)
        self.thread.start()
        return self

    def audio(self, label):
        (self.output/f'audio-{label}.txt').write_bytes(
            self.adb.shell('dumpsys', 'media.audio_flinger'))

    def sample(self):
        while not self.event.is_set():
            try:
                # Discard top's first frame, whose interval is not controlled.
                # The second measures one second; 100% means one CPU core.
                text = self.adb.shell('top', '-H', '-b', '-n', '2', '-d', '1',
                                      '-p', self.pid).decode(errors='replace')
                with (self.output/'top.txt').open('a', encoding='utf8') as f:
                    f.write(f'\nELAPSED {time.monotonic()-self.started:.3f}\n'+text)
                rows = []
                for line in text.splitlines():
                    cols = line.split()
                    if cols and cols[0] == 'TID':
                        rows = []
                    elif len(cols) >= 13 and cols[0].isdigit():
                        rows.append({'tid': int(cols[0]), 'name': cols[11],
                                     'cpu_percent': float(cols[8])})
                self.samples.append({'elapsed': time.monotonic()-self.started,
                                     'threads': rows})
                # Some kernels hide driver counters; retain their raw values.
                telemetry = self.adb.shell('sh', '-c', '''
for f in /sys/devices/system/cpu/cpu[0-9]*/cpufreq/scaling_cur_freq /sys/class/kgsl/kgsl-3d0/gpubusy /sys/class/kgsl/kgsl-3d0/gpuclk /sys/class/thermal/thermal_zone*/temp; do
  if [ -r "$f" ]; then printf '%s ' "$f"; cat "$f"; fi
done
''').decode(errors='replace')
                with (self.output/'device-counters.txt').open('a', encoding='utf8') as f:
                    f.write(f'\nELAPSED {time.monotonic()-self.started:.3f}\n'+telemetry)
            except Exception as e:
                self.errors.append(type(e).__name__)
            self.event.wait(1)

    def stop(self):
        self.event.set()
        if self.thread is None:
            return
        self.thread.join(timeout=45)
        self.audio('after')
        groups = collections.defaultdict(list)
        for sample in self.samples:
            for row in sample['threads']:
                groups[row['tid'], row['name']].append(row['cpu_percent'])
        summary = {'sample_count': len(self.samples),
                   'cpu_percent_basis': '100 percent equals one logical CPU',
                   'process_cpu_average': sum(sum(r['cpu_percent'] for r in s['threads'])
                                              for s in self.samples)/max(1, len(self.samples)),
                   'threads': sorted(({'name': name, 'mean_cpu_percent': sum(v)/len(v),
                                       'max_cpu_percent': max(v)}
                                      for (_, name), v in groups.items()),
                                     key=lambda x: -x['mean_cpu_percent']),
                   'sampling_errors': self.errors}
        (self.output/'samples.json').write_text(json.dumps(self.samples, indent=2))
        (self.output/'summary.json').write_text(json.dumps(summary, indent=2))
        self.thread = None
        return summary
