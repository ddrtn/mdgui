"""Linux diagnostic process tests; run sequentially, optional real strace via env."""
import json
import os
from pathlib import Path
import runpy
import signal
import subprocess
import sys
import tempfile
import time
import unittest

TOOL = Path(__file__).resolve().parents[2] / 'tools/diagnose-run.py'
API = runpy.run_path(str(TOOL))
STRACE = os.environ.get('MDGUI_DIAG_STRACE')


@unittest.skipUnless(sys.platform == 'linux', 'Linux process semantics')
class DiagnosticTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='mdgui-diagnostic-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.out = self.root / 'diagnostic'

    def run_command(self, command, options=()):
        result = subprocess.run([sys.executable, '-B', str(TOOL), str(self.out), *options, '--', *command],
                                capture_output=True, timeout=15)
        self.assertTrue((self.out / 'run.json').is_file(), result.stderr)
        return result, json.loads((self.out / 'run.json').read_text())

    def test_normal_command_preserves_session_and_arguments(self):
        marker = self.root / 'arguments.json'
        code = 'import os,sys,json;open(sys.argv[1],"w").write(json.dumps([os.getpgrp(),os.getsid(0),sys.argv[2:]]))'
        args = ['space and кириллица', '$(touch unwanted)', '`touch unwanted`']
        result, report = self.run_command([sys.executable, '-c', code, str(marker), *args])
        self.assertEqual(result.returncode, 0, result.stderr)
        group, session, actual = json.loads(marker.read_text())
        self.assertEqual((group, session), (report['runner']['pgid'], report['runner']['sid']))
        self.assertEqual(actual, args)
        self.assertEqual(report['instrumentation'], 'none')
        self.assertEqual(report['commandReturnCode'], 0)
        self.assertEqual(report['receivedSignals'], [])

    def test_nonzero_exit_is_not_inferred_to_be_a_signal(self):
        result, report = self.run_command([sys.executable, '-c', 'raise SystemExit(143)'])
        self.assertEqual(result.returncode, 143)
        self.assertEqual(report['commandReturnCode'], 143)
        self.assertEqual(report['signalDeliveries'], [])

    def test_real_signal_exit_is_recorded_separately(self):
        result, report = self.run_command([sys.executable, '-c', 'import os,signal;os.kill(os.getpid(),signal.SIGTERM)'])
        self.assertEqual(result.returncode, 143)
        self.assertEqual(report['commandReturnCode'], -signal.SIGTERM)

    def test_existing_diagnostics_are_preserved(self):
        self.out.mkdir()
        original = self.out / 'run.json'
        original.write_bytes(b'original report')
        result = subprocess.run([sys.executable, '-B', str(TOOL), str(self.out), '--', '/bin/true'], capture_output=True)
        self.assertEqual(result.returncode, 2)
        self.assertEqual(original.read_bytes(), b'original report')

    def test_bad_test_executable_stops_before_launch(self):
        bad = self.root / 'empty-binary'
        bad.touch(mode=0o755)
        marker = self.root / 'should-not-run'
        result, report = self.run_command([sys.executable, '-c', f'open({str(marker)!r},"w").write("bad")'],
                                         ['--require-executable', str(bad)])
        self.assertEqual(result.returncode, 2)
        self.assertEqual(report['status'], 'preflight-failed')
        self.assertFalse(marker.exists())
        self.assertEqual(bad.read_bytes(), b'')

    def test_successful_build_cannot_hide_empty_output(self):
        bad = self.root / 'bad-link-output'
        result, report = self.run_command([sys.executable, '-c', f'open({str(bad)!r},"wb").close()'],
                                         ['--produces-executable', str(bad)])
        self.assertEqual(report['commandReturnCode'], 0)
        self.assertEqual(result.returncode, 2)
        self.assertEqual(report['binaryChecks'][-1]['error'], 'empty executable')
        self.assertTrue(bad.exists())

    def test_interrupted_link_output_is_preserved_and_flagged(self):
        bad = self.root / 'interrupted-output'
        code = f'import os,signal;open({str(bad)!r},"wb").close();os.kill(os.getpid(),signal.SIGTERM)'
        result, report = self.run_command([sys.executable, '-c', code], ['--produces-executable', str(bad)])
        self.assertEqual(result.returncode, 143)
        self.assertEqual(report['commandReturnCode'], -signal.SIGTERM)
        self.assertEqual(report['binaryChecks'][-1]['error'], 'empty executable')

    def test_executable_header_checks(self):
        self.assertIsNone(API['executable_error'](sys.executable))
        f = self.root / 'executable'
        f.write_bytes(b'\x7fELF\x02')
        f.chmod(0o755)
        self.assertIn('incomplete ELF', API['executable_error'](f))
        f.write_bytes(b'#!/bin/sh\nexit 0\n')
        self.assertIsNone(API['executable_error'](f))
        f.chmod(0o644)
        self.assertEqual(API['executable_error'](f), 'not executable')

    def test_trace_parser_keeps_unknown_sender_unknown(self):
        self.out.mkdir()
        (self.out / 'trace.123').write_text('100.123 --- SIGTERM {si_signo=SIGTERM, si_code=SI_KERNEL} ---\n100.124 +++ killed by SIGTERM +++\n')
        data = API['trace_summary'](self.out)
        self.assertIsNone(data['signalDeliveries'][0]['senderPid'])
        self.assertEqual(data['processExits'][0]['signal'], 'SIGTERM')

    def runner_stop(self, traced, descendant=False):
        opts = ['--strace', STRACE] if traced else []
        code = 'import signal,time;signal.signal(signal.SIGTERM,signal.SIG_IGN);print("ready",flush=True);time.sleep(60)'
        if descendant:
            code = ('import os,signal,time;pid=os.fork();'
                    'signal.signal(signal.SIGTERM,signal.SIG_IGN) if pid==0 else None;'
                    'print("ready",flush=True) if pid==0 else None;time.sleep(60)')
        child = subprocess.Popen([sys.executable, '-B', str(TOOL), str(self.out), *opts,
                                  '--', sys.executable, '-c', code], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            deadline = time.monotonic() + 5
            while time.monotonic() < deadline:
                log = self.out / 'command.log'
                if log.exists() and b'ready' in log.read_bytes():
                    break
                time.sleep(.02)
            else:
                self.fail('child did not start')
            os.kill(child.pid, signal.SIGTERM)
            _, stderr = child.communicate(timeout=10)
            self.assertEqual(child.returncode, 143, stderr)
            report = json.loads((self.out / 'run.json').read_text())
            self.assertEqual(report['receivedSignals'][0]['senderPid'], os.getpid())
            self.assertTrue(any(x['signal'] == signal.SIGKILL for x in report['forwardedSignals']))
            for item in report['forwardedSignals']:
                info = API['process_info'](item['pid'])
                self.assertTrue(not info or info['startTicks'] != item['startTicks'] or info['state'] == 'Z')
        finally:
            if child.poll() is None:
                child.kill()
                child.communicate(timeout=5)

    def test_runner_signal_records_kernel_sender_and_cleans_child(self):
        self.runner_stop(False)

    def test_runner_waits_for_descendant_after_leader_exits(self):
        self.runner_stop(False, descendant=True)

    @unittest.skipUnless(STRACE, 'set MDGUI_DIAG_STRACE for real tracing')
    def test_traced_runner_signal_cleans_tracees(self):
        self.runner_stop(True)

    @unittest.skipUnless(STRACE, 'set MDGUI_DIAG_STRACE for real tracing')
    def test_real_strace_captures_helper_sender(self):
        sender_file = self.root / 'sender'
        code = ('import os,signal,time;parent=os.getpid();pid=os.fork();'
                f'open({str(sender_file)!r},"w").write(str(os.getpid())) if pid==0 else None;'
                'time.sleep(.4);os.kill(parent,signal.SIGTERM) if pid==0 else None;'
                'os._exit(0) if pid==0 else time.sleep(60)')
        result, report = self.run_command([sys.executable, '-c', code], ['--strace', STRACE])
        self.assertEqual(result.returncode, 143, result.stderr)
        self.assertFalse(report['traceErrors'])
        sender = int(sender_file.read_text())
        event = next(e for e in report['signalDeliveries'] if e['signal'] == 'SIGTERM')
        self.assertEqual(event['senderPid'], sender)
        self.assertNotEqual(event['pid'], sender)
        self.assertTrue(any(e['pid'] == event['pid'] and e['signal'] == 'SIGTERM' for e in report['processExits']))


if __name__ == '__main__':
    unittest.main()
