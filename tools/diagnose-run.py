#!/usr/bin/env python3
"""Linux-only diagnostic launcher for one build/test command (no shell/session change)."""
import argparse
import datetime
import json
import os
from pathlib import Path
import re
import shutil
import signal
import stat
import sys
import time


def utc():
    return datetime.datetime.now(datetime.timezone.utc).isoformat(timespec='milliseconds')


def process_info(pid):
    try:
        raw = Path(f'/proc/{pid}/stat').read_text()
        left, right = raw.index('('), raw.rindex(')')
        fields = raw[right + 2:].split()
        info = dict(pid=pid, comm=raw[left + 1:right], state=fields[0],
                    ppid=int(fields[1]), pgid=int(fields[2]), sid=int(fields[3]),
                    startTicks=int(fields[19]))
        try:
            info['exe'] = os.readlink(f'/proc/{pid}/exe')
        except OSError:
            pass
        return info
    except (OSError, ValueError, IndexError):
        return None


def executable_error(path):
    try:
        p = Path(path)
        info = p.stat()
        if not stat.S_ISREG(info.st_mode):
            return 'not a regular file'
        if not info.st_size:
            return 'empty executable'
        if not os.access(p, os.X_OK):
            return 'not executable'
        with p.open('rb') as f:
            header = f.read(64)
        if header.startswith(b'\x7fELF'):
            if len(header) < 52 or header[4] not in (1, 2):
                return 'incomplete ELF header'
            if header[4] == 2 and len(header) < 64:
                return 'incomplete ELF64 header'
        elif not header.startswith(b'#!'):
            return 'not an ELF executable or shebang script'
    except OSError as error:
        return str(error)
    return None


def trace_summary(directory):
    deliveries, exits, executions, errors = [], [], [], []
    for path in sorted(directory.glob('trace.*')):
        if not path.name[6:].isdigit() or path.is_symlink():
            continue
        pid = int(path.name[6:])
        if path.stat().st_size > 32 * 1024 * 1024:
            errors.append(f'{path.name}: exceeds 32 MiB diagnostic limit')
            continue
        with path.open(errors='replace') as source:
            for number, line in enumerate(source, 1):
                event = dict(pid=pid, evidence=f'{path.name}:{number}')
                stamp = re.match(r'^(\d+\.\d+) ', line)
                if stamp:
                    event['unixTime'] = stamp[1]
                delivered = re.search(r'--- (SIG\w+) \{(.*)\} ---', line)
                if delivered:
                    code = re.search(r'\bsi_code=([^,}]+)', delivered[2])
                    sender = re.search(r'\bsi_pid=(\d+)', delivered[2])
                    deliveries.append(dict(event, signal=delivered[1],
                        code=code[1] if code else None, senderPid=int(sender[1]) if sender else None))
                killed = re.search(r'\+\+\+ killed by (SIG\w+)', line)
                exited = re.search(r'\+\+\+ exited with (\d+)', line)
                if killed or exited:
                    exits.append(dict(event, signal=killed[1] if killed else None,
                                      exitCode=int(exited[1]) if exited else None))
                executed = re.search(r'\bexecve\("((?:[^"\\]|\\.)*)".*= 0\s*$', line)
                if executed:
                    executions.append(dict(event, executable=executed[1]))
    executions.sort(key=lambda e: float(e.get('unixTime', '0')))
    return dict(signalDeliveries=deliveries, processExits=exits,
                executions=executions, traceErrors=errors)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path, help='new diagnostic directory')
    parser.add_argument('--stage-report', type=Path, help='optional read-only corpus checkpoint JSON')
    parser.add_argument('--strace', help='optional strace with --kill-on-exit support')
    parser.add_argument('--require-executable', action='append', default=[],
                        help='check existing test/application binary before and after the command')
    parser.add_argument('--produces-executable', action='append', default=[],
                        help='check a build output after the command, even after interruption')
    # Split explicitly: argparse REMAINDER would otherwise consume launcher options.
    raw = sys.argv[1:]
    if '--' not in raw:
        parser.error('separate the command with --')
    index = raw.index('--')
    args = parser.parse_args(raw[:index])
    command = raw[index + 1:]
    if sys.platform != 'linux' or not command:
        parser.error('Linux and a command are required')
    if args.output.exists() or args.output.is_symlink():
        parser.error('output directory must be new')
    output = args.output.absolute()
    output.mkdir(parents=True)
    report = dict(schemaVersion=1, startedAt=utc(), status='preflight', command=command,
                  cwd=os.getcwd(), runner=process_info(os.getpid()), ancestors=[],
                  instrumentation='strace' if args.strace else 'none',
                  receivedSignals=[], processes={}, binaryChecks=[])
    identity = process_info(os.getppid())
    while identity and len(report['ancestors']) < 4:
        report['ancestors'].append(identity)
        identity = process_info(identity['ppid']) if identity['ppid'] > 0 else None

    def save():
        temporary = output / 'run.json.new'
        with temporary.open('w') as f:
            json.dump(report, f, ensure_ascii=False, indent=2)
            f.write('\n')
        os.replace(temporary, output / 'run.json')

    def check(paths, phase):
        good = True
        for path in paths:
            error = executable_error(path)
            report['binaryChecks'].append(dict(path=str(Path(path).absolute()), phase=phase, error=error))
            good &= error is None
        return good

    save()
    if not check(args.require_executable, 'before'):
        report.update(status='preflight-failed', finishedAt=utc(), effectiveExitCode=2)
        save()
        return 2
    resolved = shutil.which(command[0])
    tracer = shutil.which(args.strace) if args.strace else None
    if not resolved or (args.strace and not tracer):
        report.update(status='start-failed', error='command or strace unavailable',
                      finishedAt=utc(), effectiveExitCode=2)
        save()
        return 2
    argv = [resolved, *command[1:]]
    if tracer:
        argv = [tracer, '-ff', '-ttt', '-s', '256', '-I', '3', '--kill-on-exit',
                '-e', 'trace=process,signal', '-o', str(output / 'trace'), '--', *argv]
    # sigtimedwait provides the kernel sender PID for signals sent to the runner.
    # Restore the original mask in the child, without a post-fork Python callback.
    watched = {signal.SIGTERM, signal.SIGINT, signal.SIGHUP, signal.SIGQUIT}
    old_mask = signal.pthread_sigmask(signal.SIG_BLOCK, watched)
    owned = {}
    forwarded = set()
    stop_at = None
    child = None
    reaped = False
    began = time.monotonic()

    def observe(pid):
        info = process_info(pid)
        if info:
            key = f'{pid}:{info["startTicks"]}'
            report['processes'].setdefault(key, dict(info, observedAt=utc()))
            return info
        return None

    def collect():
        if args.stage_report:
            try:
                if args.stage_report.stat().st_size <= 1024 * 1024:
                    stage = json.loads(args.stage_report.read_text())
                    report['lastStageReport'] = {k: stage[k] for k in
                        ('pid', 'startedAt', 'updatedAt', 'elapsedMs', 'complete', 'stage') if k in stage}
            except (OSError, ValueError):
                pass
        pending = [child] if child else []
        if tracer:
            pending += [int(p.name[6:]) for p in output.glob('trace.*') if p.name[6:].isdigit()]
        visited = set()
        while pending:
            pid = pending.pop()
            if pid in visited or pid == os.getpid():
                continue
            visited.add(pid)
            info = observe(pid)
            if not info:
                continue
            owned.setdefault(pid, info['startTicks'])
            # QProcess can fork from a worker thread; all tasks' children matter.
            for children in Path(f'/proc/{pid}/task').glob('*/children'):
                try:
                    pending.extend(int(n) for n in children.read_text().split())
                except OSError:
                    pass

    def send_owned(number, include_tracer=False):
        for pid, born in list(owned.items()):
            if tracer and pid == child and not include_tracer:
                continue
            info = process_info(pid)
            key = (pid, born, number)
            if info and info['startTicks'] == born and info['state'] != 'Z' and key not in forwarded:
                try:
                    os.kill(pid, number)
                    forwarded.add(key)
                    report.setdefault('forwardedSignals', []).append(dict(pid=pid, startTicks=born, signal=number))
                except ProcessLookupError:
                    pass

    try:
        with (output / 'command.log').open('wb') as log:
            child = os.posix_spawn(argv[0], argv, os.environ,
                file_actions=[(os.POSIX_SPAWN_DUP2, log.fileno(), 1),
                              (os.POSIX_SPAWN_DUP2, log.fileno(), 2)], setsigmask=old_mask)
            report.update(status='running', launcherPid=child)
            collect()
            save()
            while True:
                collect()
                received = signal.sigtimedwait(watched, 0)
                if received:
                    report['receivedSignals'].append(dict(signal=received.si_signo,
                        senderPid=received.si_pid, code=received.si_code, receivedAt=utc(),
                        sender=process_info(received.si_pid) if received.si_pid > 0 else None))
                    stop_at = stop_at or time.monotonic()
                    collect()
                if stop_at is not None:
                    send_owned(report['receivedSignals'][0]['signal'])
                    if time.monotonic() - stop_at > 2:
                        send_owned(signal.SIGKILL, include_tracer=True)
                if not reaped:
                    pid, status = os.waitpid(child, os.WNOHANG)
                    if pid:
                        reaped = True
                        report['commandReturnCode'] = os.waitstatus_to_exitcode(status)
                if reaped:
                    alive = any((info := process_info(pid)) and info['startTicks'] == born
                                and info['state'] != 'Z' for pid, born in owned.items() if pid != child)
                    if stop_at is None or not alive:
                        collect()
                        break
                report['elapsedSeconds'] = round(time.monotonic() - began, 3)
                save()
                time.sleep(.1)
    except (OSError, ValueError) as error:
        report.update(status='launcher-failed', error=str(error))
    finally:
        if child and not reaped:
            collect()
            send_owned(signal.SIGKILL, include_tracer=True)
            try:
                _, status = os.waitpid(child, 0)
                report['commandReturnCode'] = os.waitstatus_to_exitcode(status)
            except ChildProcessError:
                pass
        signal.pthread_sigmask(signal.SIG_SETMASK, old_mask)
    valid = check(args.require_executable + args.produces_executable, 'after')
    report.update(trace_summary(output))
    # Sender identity may have disappeared: retain the PID and raw evidence, never
    # infer an external sender's command or a historical cause from an exit code.
    if tracer and not report['executions']:
        report['traceErrors'].append('No successful exec event captured; see command.log')
    code = report.get('commandReturnCode', 2)
    effective = 128 - code if code < 0 else code
    if report['receivedSignals']:
        effective = 128 + report['receivedSignals'][0]['signal']
    if not valid or report.get('error') or report['traceErrors']:
        effective = effective or 2
    report.update(status='finished', finishedAt=utc(),
                  elapsedSeconds=round(time.monotonic() - began, 3), effectiveExitCode=effective)
    save()
    print(f'Diagnostic report: {output / "run.json"}; exit {effective}')
    return effective


if __name__ == '__main__':
    sys.exit(main())
