#!/usr/bin/env python3
"""Run the AutoSD checks on a freshly flashed Jumpstarter QEMU guest.

This adapter uses the serial driver's documented `j <name> pipe -i` command.
No shell exit code can be inferred from a serial stream, so the remote command
emits a unique result marker, and this process exits nonzero on any failure.
"""
import argparse
import os
import re
import secrets
import sys
import time

import pexpect


def run(revision, driver, boot_timeout, test_timeout):
    if not re.fullmatch(r'[0-9a-f]{40,64}', revision):
        raise ValueError('Expected Git commit SHA')
    if not re.fullmatch(r'[a-zA-Z0-9_-]+', driver):
        raise ValueError('Invalid console driver name')
    marker = 'AUTO_APPS_CI_RESULT_' + secrets.token_hex(8) + '='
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
        # An echoed command is NOT an exact matching result line. Only the
        # shell's actual printf after executing validation matches this regex.
        console.sendline(f"bash /usr/local/libexec/auto-apps-ci-validate.sh {revision}; printf '\\n%s%d\\n' '{marker}' \"$?\"")
        console.expect(r'(?m)^' + re.escape(marker) + r'([0-9]+)\r?$', timeout=test_timeout)
        status = int(console.match.group(1))
        if status:
            raise RuntimeError(f'AutoSD target validation failed: {status}')
        console.sendline('exit')
    print('AUTO_APPS_CI_VALIDATION_PASSED', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--revision', required=True)
    parser.add_argument('--console-driver', default='serial')
    parser.add_argument('--boot-timeout', type=int, default=300)
    parser.add_argument('--test-timeout', type=int, default=480)
    args = parser.parse_args()
    run(args.revision, args.console_driver, args.boot_timeout, args.test_timeout)


if __name__ == '__main__':
    main()
