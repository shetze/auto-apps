#!/usr/bin/env python3
"""Run the AutoSD checks on a freshly flashed Jumpstarter QEMU guest.

This adapter uses the serial driver's documented `j <name> pipe -i` command.
No shell exit code can be inferred from a serial stream, so remote commands
emit unique result markers and this process exits nonzero on any failure.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import shlex
import sys
import time

VALIDATOR = '/usr/libexec/auto-apps-ci-validate.sh'
METADATA = '/etc/auto-apps-ci-build.json'
PREFLIGHT_TIMEOUT = 15
CLOCK_TOLERANCE_SECONDS = 5


def expected_hashes(revision, validation_script, metadata):
    """Compute expectations from the trusted pipeline workspace, not the guest."""
    script_bytes = Path(validation_script).read_bytes()
    metadata_bytes = Path(metadata).read_bytes()
    if not script_bytes or not metadata_bytes:
        raise ValueError('CI: empty workspace validation script or build metadata')
    document = json.loads(metadata_bytes)
    if not isinstance(document, dict) or document.get('revision') != revision:
        raise ValueError('CI: workspace build metadata revision mismatch')
    return {
        VALIDATOR: hashlib.sha256(script_bytes).hexdigest(),
        METADATA: hashlib.sha256(metadata_bytes).hexdigest(),
    }


def remote_result(console, command, phase, timeout):
    """Require an actual marker line; a command echo is never a result."""
    marker = 'AUTO_APPS_CI_RESULT_' + secrets.token_hex(8) + '='
    console.sendline(f"{command}; printf '\\n%s%d\\n' '{marker}' \"$?\"")
    try:
        console.expect(r'(?m)^' + re.escape(marker) + r'([0-9]+)\r*\n', timeout=timeout)
    except Exception as exc:
        # pexpect.TIMEOUT / EOF, or an equivalent serial transport error.
        raise RuntimeError(f'CI: {phase}: no serial result received') from exc
    status = int(console.match.group(1))
    if status:
        raise RuntimeError(f'CI: {phase} failed: {status}')


def guest_epoch(console):
    marker = 'AUTO_APPS_CI_CLOCK_' + secrets.token_hex(8) + '='
    console.sendline("ci_epoch=$(date -u +%s); "
                     f"printf '\\n%s%d:%s\\n' '{marker}' \"$?\" \"$ci_epoch\"")
    try:
        console.expect(r'(?m)^' + re.escape(marker) + r'([0-9]+):([^\r\n]*)\r*\n',
                       timeout=PREFLIGHT_TIMEOUT)
    except Exception as exc:
        raise RuntimeError('CI: guest clock read: no serial result received') from exc
    status, value = console.match.groups()
    if int(status) or not re.fullmatch(r'[0-9]{1,12}', value):
        raise RuntimeError('CI: guest clock read failed or returned an invalid epoch')
    return int(value)


def synchronize_guest_clock(console):
    """Use the pipeline node clock, without requiring guest NTP or a virtual RTC."""
    before = guest_epoch(console)
    host = int(time.time())
    print(f'CI: guest clock before: epoch={before}, pipeline epoch={host}, '
          f'offset={before - host:+d}s', flush=True)
    if abs(before - host) > CLOCK_TOLERANCE_SECONDS:
        # Take a fresh sample immediately before sending the command. Do not
        # write a hardware clock, disable verification, or depend on NTP.
        host = int(time.time())
        remote_result(console, f"date -u -s '@{host}'", 'guest clock synchronization', PREFLIGHT_TIMEOUT)
    after = guest_epoch(console)
    host = int(time.time())
    offset = after - host
    print(f'CI: guest clock after: epoch={after}, pipeline epoch={host}, '
          f'offset={offset:+d}s', flush=True)
    if abs(offset) > CLOCK_TOLERANCE_SECONDS:
        raise RuntimeError(f'CI: guest clock synchronization verification failed: offset={offset:+d}s')
    print('CI: guest clock verified', flush=True)


def validate_guest(console, revision, hashes, test_timeout):
    synchronize_guest_clock(console)
    # Hashes come from workspace files in the pipeline pod. Verify both guest
    # files before running any code supplied by the built image. The output of
    # sha256sum identifies missing/corrupted files, including AIB substitutions.
    if set(hashes) != {VALIDATOR, METADATA} or any(
            not re.fullmatch(r'[0-9a-f]{64}', digest) for digest in hashes.values()):
        raise ValueError('CI: invalid expected validation file hashes')
    records = ' '.join(shlex.quote(f'{digest}  {path}') for path, digest in hashes.items())
    remote_result(console, f"printf '%s\\n' {records} | sha256sum --check --strict",
                  'guest validation file integrity', PREFLIGHT_TIMEOUT)
    print('CI: guest validation script and build metadata hashes verified', flush=True)
    remote_result(console, f'bash {VALIDATOR} {shlex.quote(revision)}',
                  'AutoSD target validation', test_timeout)


def run(revision, driver, boot_timeout, test_timeout, validation_script, metadata):
    if not re.fullmatch(r'[0-9a-f]{40,64}', revision):
        raise ValueError('Expected Git commit SHA')
    if not re.fullmatch(r'[a-zA-Z0-9_-]+', driver):
        raise ValueError('Invalid console driver name')
    hashes = expected_hashes(revision, validation_script, metadata)
    # The RPM builder can run the standard-library-only preflight tests; the
    # exporter image supplies pexpect for the real serial connection.
    import pexpect
    with pexpect.spawn('j', [driver, 'pipe', '-i'], encoding='utf-8', codec_errors='replace', echo=False, timeout=10) as console:
        # Read only is logged, not the password sent to getty. The guest login
        # should disable echo; use the existing demo password from the manifest.
        console.logfile_read = sys.stdout
        deadline = time.monotonic() + boot_timeout
        prompt = r'(?m)(?:\[root@[^\r\n]*\]|root@[^\r\n]*|bash-[0-9.]+)# ?'
        while True:
            if time.monotonic() >= deadline:
                raise TimeoutError('AutoSD serial login timed out')
            console.send('\r')
            state = console.expect([r'(?i)login:\s*$', prompt, pexpect.TIMEOUT, pexpect.EOF], timeout=min(10, max(1, deadline-time.monotonic())))
            if state == 1:
                break
            if state == 3:
                raise RuntimeError('Serial driver disconnected before login')
            if state == 2:
                continue
            console.sendline('root')
            console.expect(r'(?i)password:\s*$', timeout=30)
            console.logfile_read = None
            console.sendline(os.environ.get('AUTO_APPS_CI_ROOT_PASSWORD', 'password'))
            try:
                console.expect(prompt, timeout=30)
            finally:
                console.logfile_read = sys.stdout
            break
        validate_guest(console, revision, hashes, test_timeout)
        console.sendline('exit')
    # Isolate the host-side marker from the last guest prompt/control sequence.
    print('\nAUTO_APPS_CI_VALIDATION_PASSED', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--revision', required=True)
    parser.add_argument('--validation-script', type=Path, required=True)
    parser.add_argument('--metadata', type=Path, required=True)
    parser.add_argument('--console-driver', default='console')
    parser.add_argument('--boot-timeout', type=int, default=300)
    parser.add_argument('--test-timeout', type=int, default=1200)
    args = parser.parse_args()
    run(args.revision, args.console_driver, args.boot_timeout, args.test_timeout,
        args.validation_script, args.metadata)


if __name__ == '__main__':
    main()
