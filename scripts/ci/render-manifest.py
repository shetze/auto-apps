#!/usr/bin/env python3
"""Generate a disposable AIB manifest from the checked-out source manifest."""
import json
from pathlib import Path
import re
import sys
import yaml


def render(manifest, metadata, image, target_script):
    # CAIB returns a registry reference (possibly with digest). AIB accepts
    # separate source/tag/digest fields. Keep localhost/auto-apps unchanged.
    if '@' in image:
        source, digest = image.rsplit('@', 1)
        if not re.fullmatch(r'sha256:[a-f0-9]{64}', digest):
            raise ValueError('Invalid app image digest')
        if ':' in source.rsplit('/', 1)[-1]:
            source = source.rsplit(':', 1)[0]
        ref = {'source': source, 'digest': digest}
    else:
        source, tag = image.rsplit(':', 1)
        if '/' not in source or not tag or tag == 'latest':
            raise ValueError('Run-specific application image tag required')
        ref = {'source': source, 'tag': tag}
    if not re.fullmatch(r'[a-zA-Z0-9._:/-]+', source):
        raise ValueError('Invalid app image source')
    if manifest['image']['selinux_mode'] != 'enforcing':
        raise ValueError('CI requires SELinux enforcing')
    for content, names in ((manifest['content'], ('auto-apps', 'auto-apps-selinux')),
                           (manifest['qm']['content'], ('auto-apps',))):
        repos = content['repos']
        repos[:] = [r for r in repos if r['id'] != 'local']
        repos.insert(0, {'id': 'local', 'baseurl': 'file:///workspace/export/', 'priority': 5})
        rpms = content['rpms']
        # auto-app is a separate starter sample, not part of this project.
        rpms[:] = [p for p in rpms if p != 'auto-app']
        for name in names:
            if rpms.count(name) != 1:
                raise ValueError(f'Expected exactly one {name} in source manifest')
            rpms[rpms.index(name)] = metadata['packages'][name]
        matches = [i for i in content['container_images'] if i.get('name') == 'localhost/auto-apps']
        if len(matches) != 1:
            raise ValueError('Expected exactly one embedded auto-apps image per partition')
        matches[0].clear()
        matches[0].update(ref, name='localhost/auto-apps')
    manifest['content']['add_files'].extend([
        {'path': '/etc/auto-apps-ci-build.json', 'text': json.dumps(metadata, sort_keys=True) + '\n'},
        {'path': '/usr/local/libexec/auto-apps-ci-validate.sh', 'text': target_script},
    ])
    return manifest


if __name__ == '__main__':
    source, metadata, image, output, script = sys.argv[1:]
    result = render(yaml.safe_load(Path(source).read_text()), json.loads(Path(metadata).read_text()), image, Path(script).read_text())
    Path(output).write_text(yaml.safe_dump(result, sort_keys=False, width=1000))
