"""How the Innioasis Y1 starts Reborn (docs/planning/Y1-REBORN-PLAN.md §18): S90y1-reborn runs the platform's session
daemon, which makes /run/y2/hardware and names the program in front, without the Y2's boot-gate."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
S90 = ROOT / 'initramfs/y1-reborn/etc/init.d/S90y1-reborn'
S90_Y2 = ROOT / 'buildroot/package/y2-session/S90y2-session'
OVERLAY = ROOT / 'buildroot/board/y2/production-overlay/usr/libexec/y2'


def commands(text):
    return '\n'.join(line for line in text.splitlines() if not line.lstrip().startswith('#'))


class Y1Session(unittest.TestCase):
    def run_s90(self, action, pending=False):
        """S90 with its paths below a temporary root, its data ready and start-stop-daemon recorded."""
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            for name in ('bin', 'proc', 'data/system/platform'):
                (base / name).mkdir(parents=True)
            (base / 'proc/mounts').write_text('/dev/loop1 /data ext4 rw 0 0\n')
            (base / 'data/.y2data-schema').write_text('1\n')
            if pending:
                (base / 'data/system/platform/maintenance-pending').touch()
            for name in ('start-stop-daemon', 'amixer'):
                tool = base / 'bin' / name
                tool.write_text(f'#!/bin/sh\necho "{name} $*" >> {base}/calls\n')
                tool.chmod(0o755)
            text = S90.read_text().replace('/proc/mounts', f'{base}/proc/mounts')
            text = re.sub(r'(?<![\w./])/data/', f'{base}/data/', text)
            script = base / 'S90'
            script.write_text(text)
            result = subprocess.run(['sh', str(script), action], capture_output=True, text=True,
                                    env={'PATH': f'{base}/bin:/usr/bin:/bin'})
            calls = base / 'calls'
            return result, calls.read_text().splitlines() if calls.exists() else []

    def test_start_runs_the_session_daemon_under_the_platform_supervisor(self):
        result, calls = self.run_s90('start')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(calls, [
            'amixer -q -c Y2Audio sset Speaker off',
            'start-stop-daemon -S -q -b -m -p /run/y2/session-supervisor.pid '
            '-x /usr/libexec/y2/platform-supervise -- session session-daemon'])
        self.assertIn('session:session-daemon', (OVERLAY / 'platform-supervise').read_text())

    def test_the_power_daemons_session_stop_ends_it(self):
        # The shutdown runs the root's own S90y2-session stop, which knows the session by this pid file.
        self.assertIn('start-stop-daemon -K -p /run/y2/session-supervisor.pid', S90_Y2.read_text())
        _, calls = self.run_s90('stop')
        self.assertEqual(calls, ['start-stop-daemon -K -q -p /run/y2/session-supervisor.pid'])

    def test_a_pending_reset_keeps_it_off(self):
        result, calls = self.run_s90('start', pending=True)
        self.assertEqual((result.returncode, calls), (1, []))

    def test_no_wait_for_radio_records_the_y1_never_makes(self):
        self.assertIn('/run/y2/factory/ready', (OVERLAY / 'boot-gate').read_text())
        self.assertNotIn('boot-gate', commands(S90.read_text()))

    def test_the_kernel_names_the_jack_state_and_filters_apps(self):
        hardware = (ROOT / 'platform/crates/y2-platform/src/commands/session/hardware.rs').read_text()
        codec = (ROOT / 'kernel/y1/mt6323-codec.c').read_text()
        self.assertIn('/sys/bus/platform/drivers/y1-mt6323-codec/*/jack', hardware)
        self.assertIn('.name = "y1-mt6323-codec", .of_match_table = y1_codec_match, .dev_groups = y1_codec_groups', codec)
        self.assertIn('"state=%d\\n"', codec)
        config = (ROOT / 'kernel/config/y1-production.config').read_text().splitlines()
        self.assertIn('CONFIG_SECCOMP_FILTER=y', config)


if __name__ == '__main__':
    unittest.main()
