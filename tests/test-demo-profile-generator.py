#!/usr/bin/env python3
"""Exercise the native generator without running systemd or QEMU."""
from pathlib import Path
import sys
import tempfile
import subprocess
import unittest

GENERATOR = Path(sys.argv.pop(1)).resolve()
DEFAULTS = Path(__file__).resolve().parents[1] / 'config/profiles/defaults'

class GeneratorTests(unittest.TestCase):
    def test_root_and_qm_dropins(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            for scope in ('root','qm'):
                output = root / scope
                output.mkdir()
                subprocess.run([GENERATOR, '--generate', DEFAULTS, output, scope], check=True)
                self.assertEqual({p.parent.name for p in output.rglob('*.conf')},
                                 {'multimedia.service.d'} if scope=='qm' else
                                 {'qm.service.d','engine.service.d','multimedia.service.d','sensors.service.d'})
                mm = (output/'multimedia.service.d/90-auto-apps-profile.conf').read_text()
                self.assertIn('AllowedCPUs=1\n', mm)
                self.assertIn('MemoryMax=infinity\n', mm)
            qm = (root/'root/qm.service.d/90-auto-apps-profile.conf').read_text()
            self.assertIn('MemoryMax=40%\n', qm)
            self.assertIn('CPUWeight=idle\n', qm)
            custom = root/'custom'
            custom.write_text(DEFAULTS.read_text().replace('qm.memory_max=40','qm.memory_max=35').replace('engine.affinity=2','engine.affinity=1'))
            subprocess.run([GENERATOR,'--generate',custom,root/'root','root'],check=True)
            self.assertIn('MemoryMax=35%\n',(root/'root/qm.service.d/90-auto-apps-profile.conf').read_text())
            self.assertIn('AllowedCPUs=0\n',(root/'root/engine.service.d/90-auto-apps-profile.conf').read_text())
            custom.write_text('version=1\n')
            self.assertNotEqual(subprocess.run([GENERATOR,'--generate',custom,root/'root','root']).returncode,0)

if __name__=='__main__': unittest.main()
