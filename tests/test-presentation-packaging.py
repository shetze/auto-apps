#!/usr/bin/env python3
"""Check the SPEC's actual profile-install fragment without an RPM build host."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import importlib.util
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]

class PackagingTests(unittest.TestCase):
    def test_profile_manifest_is_dynamic(self):
        spec = (ROOT / 'auto-apps.spec.in').read_text()
        fragment = spec.split('# Keep the deployed profile namespace unchanged;', 1)[1]
        fragment = fragment[fragment.index(': > '):fragment.index('\ninstall -m 0600 docs/presentation/')]
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            shutil.copytree(ROOT / 'config/profiles', root / 'config/profiles')
            shutil.copyfile(root/'config/profiles/defaults', root/'config/profiles/another-profile')
            target = root/'dest/etc/auto-apps';target.mkdir(parents=True)
            script = fragment.replace('%{_builddir}',str(root)).replace('%{buildroot}',str(root/'dest')).replace('%{_sysconfdir}','/etc').replace('%%','%')
            subprocess.run(['sh','-ec',script],cwd=root,check=True)
            names = sorted(p.name for p in (root/'config/profiles').iterdir())
            self.assertEqual(sorted(p.name for p in target.iterdir()), names)
            self.assertEqual((root/'auto-apps-profile-files.list').read_text().splitlines(), [f'%config(noreplace) %attr(0600,root,root) /etc/auto-apps/{n}' for n in names])
            for f in target.iterdir(): self.assertEqual(f.stat().st_mode & 0o777, 0o600)
            (root/'config/profiles/bad.name').write_text('invalid')
            self.assertNotEqual(subprocess.run(['sh','-ec',script],cwd=root,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL).returncode,0)
        self.assertIn('%files -f %{_builddir}/auto-apps-profile-files.list',spec)
        self.assertIn('docs/presentation/presentation.md',spec)
        self.assertIn('docs/presentation/presentation.demo',spec)
        for path in ('config/defaults','config/bare-metal','config/presentation.md','config/presentation.demo'):
            self.assertFalse((ROOT/path).exists())

    def test_slide_sources(self):
        # Every allowed slide has an editable SVG and an identical generated
        # terminal data source; illustrations cannot silently become stale.
        path = ROOT/'tools/create-presentation-slides.py'
        spec=importlib.util.spec_from_file_location('slides',path)
        mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod)
        header=(ROOT/'presentation-slides.hpp').read_text()
        for slide in mod.SLIDES:
            name=slide[0];file=ROOT/'docs/images'/f'presentation-{name.lower()}.svg'
            self.assertEqual(file.read_text(),mod.svg(slide));ET.parse(file)
            self.assertIn('SLIDE:'+name,header)
        demo=(ROOT/'docs/presentation/presentation.demo').read_text()
        for line in demo.splitlines():
            if line.startswith('at ') and ' SLIDE:' in line:
                self.assertIn(line.split()[-1],header)

if __name__ == '__main__': unittest.main()
