#!/usr/bin/env python3
"""Re-cut the verified reference recording into chapter clips on a workstation.

No network, no TTS, no target-system access. ffmpeg and the supplied MP4 are
required. The manifest binds the source bytes and exact sample intervals.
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
        for a,b in clip['source_intervals_seconds']:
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
        for a,b in clip['source_intervals_seconds']:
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('recording',type=Path)
    parser.add_argument('destination',type=Path)
    parser.add_argument('--manifest',type=Path,default=Path(__file__).resolve().parents[1]/'docs/presentation/audio-chapters/recording-cuts.json')
    args = parser.parse_args()
    prepare(args.recording,args.destination,json.loads(args.manifest.read_text()))


if __name__ == '__main__':
    main()
