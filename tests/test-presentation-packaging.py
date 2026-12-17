#!/usr/bin/env python3
"""Check the SPEC's actual profile-install fragment without an RPM build host."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import importlib.util
import io
import contextlib
import json
import re
import wave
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

    def test_calibrated_audio_cuts_and_exact_padding(self):
        path = ROOT/'tools/prepare-presentation-audio.py'
        spec = importlib.util.spec_from_file_location('prepare_audio', path)
        mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod)
        manifest = json.loads((ROOT/'docs/presentation/audio-chapters/recording-cuts.json').read_text())
        sheet = json.loads((ROOT/'docs/presentation/audio-chapters/cue-sheet.json').read_text())
        archived = json.loads((ROOT/'docs/presentation/audio-chapters/2026-12-14-cuts.json').read_text())
        mod.check_manifest(archived)
        self.assertEqual(manifest['mode'], 'calibrated')
        mod.check_manifest(manifest)
        bad = json.loads(json.dumps(manifest))
        bad['clips'][0]['target_offsets_seconds'][1] = 0
        with self.assertRaises(ValueError):
            mod.check_manifest(bad)
        self.assertEqual(manifest['source_recording'], sheet['source_recording'])
        self.assertEqual(manifest['source_recording'], 'ElevenLabs_Auto_Apps_Demo_v2-03.mp3')
        mod.check_manifest(json.loads((ROOT/'docs/presentation/audio-chapters/v2-02-cuts.json').read_text()))
        # No missing or duplicated speech and no silence added by the renderer.
        end = 0
        for clip in manifest['clips']:
            start = end
            for (a, b), offset in zip(clip['source_intervals_seconds'], clip['target_offsets_seconds']):
                self.assertAlmostEqual(a, end)
                self.assertAlmostEqual(offset, a-start)
                end = b
            self.assertAlmostEqual(end-start, clip['target_duration_seconds'])
        self.assertAlmostEqual(end, manifest['source_duration_seconds'])
        self.assertFalse(any(p['added_pause_seconds'] for c in sheet['chapters'] for p in c['paragraphs']))
        for c in sheet['chapters'][:-1]:
            cursor = c['leading_silence_seconds']
            for para in c['paragraphs']:
                self.assertAlmostEqual(para['offset_seconds_in_chapter'], cursor)
                self.assertAlmostEqual(para['pause_after_seconds'],
                                       para['source_gap_seconds'] + para['added_pause_seconds'])
                cursor += para['measured_speech_seconds'] + para['pause_after_seconds']
            self.assertAlmostEqual(cursor, c['prepared_audio_duration_seconds'])
        self.assertIn("install(FILES docs/presentation/audio-chapters/recording-cuts.json", (ROOT / "CMakeLists.txt").read_text())
        self.assertIn("%{_datadir}/auto-apps/presentation/recording-cuts.json", (ROOT / "auto-apps.spec.in").read_text())
        self.assertEqual(len(manifest['clips']), 13)
        for clip, chapter in zip(manifest['clips'], sheet['chapters']):
            self.assertEqual(clip['file'], chapter['audio_file'])
            self.assertEqual(clip['target_duration_seconds'], chapter['prepared_audio_duration_seconds'])
            self.assertEqual(len(clip['target_offsets_seconds']), len(chapter['paragraphs']))
            for (a, b), offset, p in zip(clip['source_intervals_seconds'],
                                         clip['target_offsets_seconds'], chapter['paragraphs']):
                self.assertAlmostEqual(offset + p['source_start_seconds'] - a, p['offset_seconds_in_chapter'])
                self.assertGreaterEqual(b + 1e-6, p['source_start_seconds'] + p['measured_speech_seconds'])
            self.assertTrue(all(p['text'].strip() for p in chapter['paragraphs']))
        self.assertIsNone(sheet['chapters'][-1]['audio_file'])
        # Two separated source intervals: retain exact samples and pad to slot.
        with tempfile.TemporaryDirectory() as d:
            dest=Path(d)/'clip.wav'
            raw=io.BytesIO(b'\x01'*mod.FRAME_BYTES*mod.RATE)
            mod.write_clip(raw,dest,{'source_intervals_seconds':[[0.1,0.2],[0.3,0.4]],'target_duration_seconds':0.25})
            with wave.open(str(dest),'rb') as f:
                self.assertEqual(f.getnframes(),mod.frames(0.25))
                data=f.readframes(f.getnframes())
                self.assertEqual(data,b'\x01'*mod.FRAME_BYTES*mod.frames(0.2)+b'\x00'*mod.FRAME_BYTES*mod.frames(0.05))
        bad = json.loads(json.dumps(archived));bad['clips'][0]['target_duration_seconds'] = 1
        with self.assertRaises(ValueError):mod.check_manifest(bad)
        bad = json.loads(json.dumps(archived));bad['clips'][1]['source_intervals_seconds'][0][0]=0
        with self.assertRaises(ValueError):mod.check_manifest(bad)

    def test_presentation_generation(self):
        spec = importlib.util.spec_from_file_location('generator', ROOT/'tools/generate-presentation.py')
        gen = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(gen)
        self.assertEqual(gen.generate(gen.DIRECTORY, check=True), 0)
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            (d/'audio-chapters').mkdir()
            fixed = ['presentation.demo', 'audio-chapters/cue-sheet.json']
            for name in fixed + ['presentation-source.md']:
                shutil.copyfile(gen.DIRECTORY/name, d/name)
            src = d/'presentation-source.md'
            original = src.read_text()
            intro = '[CHAPTER INTRO]'
            src.write_text(original.replace(intro, intro + '\n\nHello\nworld.\n\n[PAUSE 0.5s]\n\nSecond.'))
            self.assertEqual(gen.generate(d), 0)
            clean = (d/'presentation-elevenlabs.txt').read_text()
            self.assertTrue(clean.startswith('Hello world.\n\nSecond.'))
            self.assertNotIn('[PAUSE', clean)
            self.assertNotIn('[CHAPTER', clean)
            self.assertNotIn((d/'audio-chapters/13-NOT_VERIFIED.txt').read_text().strip(), clean)
            self.assertIn('[PAUSE 0.5s]', (d/'presentation-narration.txt').read_text())
            self.assertIn('<!-- PAUSE 0.5s -->', (d/'presentation.md').read_text())
            self.assertTrue((d/'audio-chapters/00-INTRO.txt').read_text().startswith('Hello world.'))
            src.write_text(original)
            with contextlib.redirect_stderr(io.StringIO()) as errors:
                self.assertEqual(gen.generate(d, check=True), 1)
            self.assertIn("00-INTRO.txt", errors.getvalue())
            self.assertEqual((d/'presentation-elevenlabs.txt').read_text(), clean)
            self.assertEqual(gen.generate(d), 0)
            self.assertEqual(gen.generate(d, check=True), 0)
            for name in fixed + list(gen.render(d)[0]):
                self.assertEqual((d/name).read_bytes(), (gen.DIRECTORY/name).read_bytes())
            for wrong in ('[CHAPTER CPU]', intro+'\n\n[PAUSE -1s]', intro+'\nSpeech'):
                src.write_text(original.replace(intro, wrong))
                with self.assertRaises(ValueError):
                    gen.generate(d)

    def test_speaker_and_runner_documents(self):
        directory = ROOT / 'docs/presentation'
        manuscript = (directory / 'presentation.md').read_text()
        narration = (directory / 'presentation-narration.txt').read_text()
        spoken = [p for p in narration.splitlines() if p and not p.startswith('[')]
        self.assertEqual([p for p in manuscript.splitlines() if p in set(spoken)], spoken)
        self.assertEqual(re.findall(r'<!-- PAUSE ([\d.]+)s', manuscript),
                         re.findall(r'\[PAUSE ([\d.]+)s\]', narration))
        planned = [(round(float(t) * 1000), action) for _, t, action in
                   (line.split() for line in (directory / 'presentation.demo').read_text().splitlines()
                    if line.startswith('at '))]
        rows = re.findall(r'^\| (\d+):([\d.]+) \| `([^`]+)` \|$',
                          (directory / 'scene-timing.md').read_text(), re.M)
        self.assertEqual([(int(m)*60000 + round(float(s)*1000), action)
                          for m, s, action in rows], planned)

    def test_external_presentation_and_return_to_monitor(self):
        directory = ROOT / 'docs/presentation'
        deck = (directory / 'external-slides.html').read_text()
        self.assertEqual(len(re.findall(r'<section[ >]', deck)), 6)
        for src in re.findall(r'<img src="([^"]+)"', deck):
            self.assertTrue((directory / src).is_file())
        cues = [line.split()[2] for line in (directory / 'presentation.demo').read_text().splitlines()
                if line.startswith('at ')]
        self.assertEqual(cues[cues.index('SYNC:MUTEX')-1], 'VIEW:MONITOR')
        cpu = json.loads((directory / 'slides/cpu.json').read_text())
        self.assertIn('80 + 25 ms per 100 ms', cpu['elements'][0]['lines'])

    def test_cmake_measurement_slide_targets(self):
        # Check the literal source lists used by this project's CMake file
        # before invoking CMake (which also needs the native toolchain).
        # The real CMake configure/build remains the authoritative check.
        cmake = (ROOT / 'CMakeLists.txt').read_text()
        targets = {name: sources.split() for name, sources in re.findall(
            r'^\s*add_executable\s*\(\s*([^\s()]+)\s+([^()]*)\)',
            cmake, flags=re.MULTILINE)}
        required = {
            'multimedia-service': {'mm-slide-renderer.cpp', 'mm-slide-renderer.hpp',
                                   'mm-slide-server.hpp', 'mm-slide-protocol.hpp'},
            'multimedia-client': {'measurement-client.hpp', 'mm-slide-client.hpp',
                                  'mm-slide-protocol.hpp', 'controller-measurement-protocol.hpp'},
            'controller-service': {'controller-measurements.hpp', 'controller-measurement-protocol.hpp'},
            'presentation-evidence-test': {'tests/presentation-evidence-test.cpp',
                                           'controller-measurements.hpp'},
            'mm-slide-test': {'tests/mm-slide-test.cpp', 'mm-slide-renderer.cpp'},
        }
        for target, sources in required.items():
            with self.subTest(target=target):
                self.assertIn(target, targets, 'Missing updated CMake target')
                self.assertFalse(sources - set(targets[target]),
                                 f'{target}: missing new sources {sources - set(targets[target])}')
        for target, sources in targets.items():
            for source in sources:
                if source.endswith(('.c', '.cpp', '.h', '.hpp')) and '$' not in source:
                    with self.subTest(target=target, source=source):
                        self.assertTrue((ROOT / source).is_file(),
                                        f'{target}: source file missing: {source}')
        for retired in ('presentation-evidence.hpp', 'presentation-slides.hpp'):
            self.assertNotIn(retired, cmake, f'Obsolete CMake source: {retired}')
            self.assertFalse((ROOT / retired).exists(), f'Obsolete header: {retired}')
        self.assertIn('MM_DEFAULT_SLIDE_DIR=', cmake)
        self.assertIn('add_test(NAME mm-slide-test ', cmake)
        self.assertIn('docs/presentation/slides/', cmake)
        self.assertIn('%{_datadir}/auto-apps/slides/', (ROOT / 'auto-apps.spec.in').read_text())

    def test_slide_sources(self):
        # Every allowed slide has an editable SVG and an identical generated
        # terminal data source; illustrations cannot silently become stale.
        path = ROOT/'tools/create-presentation-slides.py'
        spec=importlib.util.spec_from_file_location('slides',path)
        mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod)
        slide_dir=ROOT/'docs/presentation/slides'
        self.assertFalse((ROOT/'presentation-slides.hpp').exists())
        for slide in mod.slide_sources():
            name=slide[0];file=ROOT/'docs/images'/f'presentation-{name.lower()}.svg'
            self.assertEqual(file.read_text(),mod.svg(slide));ET.parse(file)
        demo=(ROOT/'docs/presentation/presentation.demo').read_text()
        for line in demo.splitlines():
            if line.startswith('at ') and (' SLIDE:' in line or ' PREFETCH:SLIDE:' in line):
                name=line.split('SLIDE:',1)[1].split(':')[0].lower()
                self.assertEqual(json.loads((slide_dir/(name+'.json')).read_text())['id'],name)
        self.assertIn('docs/presentation/slides/',(ROOT/'CMakeLists.txt').read_text())
        self.assertIn('%{_datadir}/auto-apps/slides/',(ROOT/'auto-apps.spec.in').read_text())

if __name__ == '__main__': unittest.main()
