#!/usr/bin/env python3
"""Generate a disposable AIB manifest from the checked-out source manifest."""
import json
from pathlib import Path
import re
import sys
import yaml


def render(manifest, metadata, image):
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
    # AIB expands manifest variables in inline text (e.g. $name in Bash).
    # Copy opaque files by reference instead; CAIB uploads relative references
    # from the generated manifest's directory into the build workspace.
    files = manifest['content']['add_files']
    additions = [
        {'path': '/etc/auto-apps-ci-build.json', 'source_path': './metadata.json'},
        {'path': '/usr/libexec/auto-apps-ci-validate.sh', 'source_path': './validate-target.sh'},
    ]
    for entry in additions:
        if any(f['path'] == entry['path'] for f in files):
            raise ValueError(f'Duplicate CI file destination: {entry["path"]}')
    files.extend(additions)
    return manifest


def write_bundle(source, metadata, image, output, script):
    """Write the generated manifest and its two byte-exact local references."""
    metadata_bytes = metadata.read_bytes()
    script_bytes = script.read_bytes()
    if not metadata_bytes or not script_bytes:
        raise ValueError('Empty CI metadata or validation script')
    result = render(yaml.safe_load(source.read_text()), json.loads(metadata_bytes), image)
    # The RPM-stage metadata normally already resides beside the generated
    # manifest. Do not reserialize it: the validation stage hashes these bytes.
    output.parent.mkdir(parents=True, exist_ok=True)
    for destination, content in ((output.parent / 'metadata.json', metadata_bytes),
                                 (output.parent / 'validate-target.sh', script_bytes)):
        if not destination.exists() or destination.read_bytes() != content:
            destination.write_bytes(content)
    output.write_text(yaml.safe_dump(result, sort_keys=False, width=1000))


if __name__ == '__main__':
    source, metadata, image, output, script = sys.argv[1:]
    write_bundle(Path(source), Path(metadata), image, Path(output), Path(script))
