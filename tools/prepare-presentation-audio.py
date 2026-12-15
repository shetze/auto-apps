#!/usr/bin/env python3
"""Build synchronized chapters from the verified ElevenLabs MP3 with FFmpeg.

For an archived recording, pass the matching original cuts via --manifest.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile
import wave

RATE = 48000
CHANNELS = 2
WIDTH = 2
FRAME_BYTES = CHANNELS * WIDTH


def frames(seconds):
    return round(seconds * RATE)


def check_manifest(manifest):
    if manifest.get('schema_version') != 1 or not re.fullmatch(r'[0-9a-f]{64}', manifest.get('source_sha256', '')):
        raise ValueError('Invalid recording manifest')
    last = 0
    names = set()
    for clip in manifest['clips']:
        name = clip['file']
        if not re.fullmatch(r'\d{2}-[A-Z_]+\.m4a', name) or name in names:
            raise ValueError(f'Invalid/duplicate output name: {name}')
        names.add(name)
        duration = 0
        offsets = clip.get('target_offsets_seconds')
        if offsets is not None and len(offsets) != len(clip['source_intervals_seconds']):
            raise ValueError('Missing paragraph offsets')
        for index, (a, b) in enumerate(clip['source_intervals_seconds']):
            if offsets is not None:
                offset = frames(offsets[index])
                if offset < duration:
                    raise ValueError('Overlapping paragraph offsets')
                duration = offset
            if not last <= a < b <= manifest['source_duration_seconds']:
                raise ValueError(f'Invalid or overlapping source interval in {name}')
            last = b
            duration += frames(b)-frames(a)
        if duration == 0 or duration > frames(clip['target_duration_seconds']):
            raise ValueError(f'Cannot fit source speech into {name} without truncation')


def write_clip(raw, target, clip):
    """Produce exactly the declared number of PCM frames (never truncate)."""
    total = frames(clip['target_duration_seconds'])
    count = 0
    with wave.open(str(target), 'wb') as out:
        out.setnchannels(CHANNELS)
        out.setsampwidth(WIDTH)
        out.setframerate(RATE)
        offsets = clip.get('target_offsets_seconds')
        for index, (a, b) in enumerate(clip['source_intervals_seconds']):
            if offsets is not None:
                offset = frames(offsets[index])
                if not count <= offset <= total:
                    raise ValueError('Invalid paragraph offset')
                out.writeframesraw(bytes((offset - count) * FRAME_BYTES))
                count = offset
            size = frames(b)-frames(a)
            if size < 0 or count + size > total:
                raise ValueError('Source exceeds declared duration')
            raw.seek(frames(a)*FRAME_BYTES)
            left = size*FRAME_BYTES
            while left:
                data = raw.read(min(left, 1024*1024))
                if not data:
                    raise ValueError('Source audio ended before the selected interval')
                out.writeframesraw(data)
                left -= len(data)
            count += size
        out.writeframesraw(b'\0' * ((total-count)*FRAME_BYTES))


def prepare(source, destination, manifest):
    check_manifest(manifest)
    with source.open('rb') as f:
        digest = hashlib.file_digest(f, 'sha256').hexdigest()
    if digest != manifest['source_sha256']:
        raise ValueError('Wrong recording: SHA256 does not match the calibrated cuts')
    destination.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        raw_path = Path(tmp)/'source.pcm'
        subprocess.run(['ffmpeg','-nostdin','-v','error','-i',str(source),'-map','0:a:0','-vn','-ar',str(RATE),'-ac',str(CHANNELS),'-f','s16le',str(raw_path)],check=True)
        with raw_path.open('rb') as raw:
            for clip in manifest['clips']:
                wav = Path(tmp)/'clip.wav'
                write_clip(raw, wav, clip)
                output = destination/clip['file']
                if output.exists():
                    raise FileExistsError(output)
                subprocess.run(['ffmpeg','-nostdin','-v','error','-i',str(wav),'-c:a','aac','-b:a','112k','-movflags','+faststart',str(output)],check=True)
                print(f"{output.name}: {clip['target_duration_seconds']:.2f} s",flush=True)


def prepare_paragraphs(source, destination, manifest, sheet):
    """Align locally recorded paragraphs, preserving the planned pause floor."""
    chapters = sheet['chapters']
    clips = manifest['clips']
    if (manifest.get('mode') != 'estimated' or len(clips) != 13
            or len(chapters) != len(clips) + 1):
        raise ValueError('Expected the four-part presentation manifest')
    # Stage all chapters before publishing. A late overrun should be retryable.
    destination.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination) as tmp:
        staged = []
        for i, (clip, chapter) in enumerate(zip(clips, chapters)):
            stem = f"{i:02d}-{clip['chapter']}"
            if (not re.fullmatch(r'\d{2}-[A-Z_]+', stem)
                    or chapter['chapter'] != clip['chapter']
                    or clip['file'] != stem + '.m4a'
                    or chapter['audio_file'] != clip['file']):
                raise ValueError(f'Unexpected chapter at index {i}')
            target = destination / clip['file']
            if target.exists():
                raise FileExistsError(target)
            duration = clip['target_duration_seconds']
            if not 0 < duration <= 600 or duration != chapter['prepared_audio_duration_seconds']:
                raise ValueError(f'Invalid slot for {stem}')
            # A pre-timed chapter already contains its internal pauses.
            # Otherwise align each numbered paragraph independently.
            whole = source / (stem + '.wav')
            if whole.is_file() and (source / stem).is_dir():
                raise ValueError(f'Ambiguous chapter and paragraph inputs for {stem}')
            if whole.is_file():
                parts = [(whole, dict(offset_seconds_in_chapter=0,
                                      estimated_speech_seconds=duration,
                                      pause_after_seconds=0))]
            else:
                parts = [(source / stem / f'{j:03d}.wav', p)
                         for j, p in enumerate(chapter['paragraphs'], 1)]
            cursor = 0
            wav = Path(tmp) / 'chapter.wav'
            with wave.open(str(wav), 'wb') as out:
                out.setparams((CHANNELS, WIDTH, RATE, frames(duration), 'NONE', ''))
                for path, p in parts:
                    span = p['estimated_speech_seconds'] + p['pause_after_seconds']
                    if cursor != p['offset_seconds_in_chapter'] or not 0 < span <= duration - cursor:
                        raise ValueError(f'Invalid offset or length at {path}')
                    pcm = subprocess.run([
                        'ffmpeg', '-nostdin', '-v', 'error', '-i', str(path),
                        '-map', '0:a:0', '-vn', '-ar', str(RATE), '-ac', str(CHANNELS),
                        '-f', 's16le', 'pipe:1'], check=True, stdout=subprocess.PIPE).stdout
                    if not pcm or len(pcm) > frames(p['estimated_speech_seconds']) * FRAME_BYTES:
                        raise ValueError(f'{path} is empty or exceeds its speech slot '
                                         f'({len(pcm)/FRAME_BYTES/RATE:.3f}s vs '
                                         f'{p["estimated_speech_seconds"]}s)')
                    out.writeframesraw(pcm)
                    out.writeframesraw(bytes(frames(span) * FRAME_BYTES - len(pcm)))
                    cursor += span
            if cursor != duration:
                raise ValueError(f'Incomplete chapter {stem}')
            audio = Path(tmp) / target.name
            subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-i', str(wav),
                            '-c:a', 'aac', '-b:a', '112k', '-movflags', '+faststart',
                            str(audio)], check=True)
            staged.append((audio, target))
        for audio, target in staged:
            audio.rename(target)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('recording',type=Path)
    parser.add_argument('destination',type=Path)
    parser.add_argument('--manifest',type=Path,default=Path(__file__).resolve().parents[1]/'docs/presentation/audio-chapters/recording-cuts.json')
    args = parser.parse_args()
    manifest = json.loads(args.manifest.read_text())
    if manifest.get('schema_version') == 2:
        sheet = json.loads(args.manifest.with_name('cue-sheet.json').read_text())
        prepare_paragraphs(args.recording, args.destination, manifest, sheet)
    else:
        prepare(args.recording, args.destination, manifest)


if __name__ == '__main__':
    main()
