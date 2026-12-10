#!/usr/bin/env python3
"""Collect only the matching application and SELinux RPMs; record file hashes."""
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys


def query(path, fmt):
    return subprocess.check_output(['rpm', '-qp', '--qf', fmt, str(path)], text=True).strip()


def main(source, out, revision):
    found = {}
    for path in sorted(source.glob('*/*.rpm')):
        name, vr, arch, srpm = query(path, '%{NAME} %{VERSION}-%{RELEASE} %{ARCH} %{SOURCERPM}').split()
        if name not in ('auto-apps', 'auto-apps-selinux'):
            continue
        if name in found:
            raise ValueError(f'Multiple RPMs for {name}')
        found[name] = (path, vr, arch, srpm)
    app, policy = (found[name] for name in ('auto-apps', 'auto-apps-selinux'))
    if app[1] != policy[1] or app[3] != policy[3] or app[2] != 'aarch64' or policy[2] != 'noarch':
        raise ValueError(f'RPM version, source or architecture mismatch: {found}')
    metadata = {'revision': revision, 'version_release': app[1], 'source_rpm': app[3], 'packages': {}, 'files': {}}
    required = {'/usr/bin/' + name for name in ('engine-service', 'multimedia-service', 'multimedia-client', 'sensors-service', 'controller-service', 'controller-qm-agent', 'controller-host-agent', 'auto-apps-profile-config', 'radio')}
    required.update(('/usr/share/auto-apps/vsomeip-ipc.json', '/usr/share/selinux/packages/automotive/auto-apps.pp', '/etc/auto-apps/defaults',
                     '/usr/lib/systemd/system-generators/auto-apps-profile-generator',
                     '/usr/lib/systemd/system/auto-apps-config.service'))
    for name, (path, vr, arch, srpm) in found.items():
        metadata['packages'][name] = f'{name}-{vr}.{arch}'
        shutil.copy2(path, out / 'repo' / path.name)
        for line in query(path, '[%{FILENAMES}\t%{FILEDIGESTS}\n]').splitlines():
            if '\t' not in line:
                continue
            filename, digest = line.split('\t', 1)
            if filename in required:
                if not re.fullmatch('[a-f0-9]{64}', digest):
                    raise ValueError(f'Expected SHA256 file digest for {filename}')
                metadata['files'][filename] = digest
    if required != metadata['files'].keys():
        raise ValueError(f'Missing RPM files: {required - metadata["files"].keys()}')
    shutil.copy2(app[0], out / 'app-context' / 'auto-apps.rpm')
    (out / 'metadata.json').write_text(json.dumps(metadata, indent=2, sort_keys=True) + '\n')
    print(json.dumps(metadata, indent=2))


if __name__ == '__main__':
    main(Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3])
