#!/usr/bin/env python3
"""Regenerate the editable presentation illustrations and from the runtime JSON slide library.
No external dependencies. All diagrams are conceptual, never measured results.
"""
from pathlib import Path
from html import escape
import json

ROOT = Path(__file__).resolve().parents[1]
SLIDE_DIR = ROOT / 'docs/presentation/slides'

def slide_sources():
    for path in sorted(SLIDE_DIR.glob('*.json')):
        data = json.loads(path.read_text())
        if data.get('layout') not in ('columns', 'flow', 'architecture', 'timeline'):
            continue
        yield (data['id'].upper(), data['title'], [(x['title'], x['lines']) for x in data['elements']], data['takeaway'])


def svg(slide):
    name, title, panels, takeaway = slide
    out = ['<svg xmlns="http://www.w3.org/2000/svg" width="1600" height="900" viewBox="0 0 1600 900">',
           '<rect width="1600" height="900" fill="#101b2c"/>',
           '<rect x="64" y="60" width="8" height="58" rx="4" fill="#30d5c8"/>',
           '<g font-family="DejaVu Sans, sans-serif">',
           '<text x="92" y="86" fill="#94a8be" font-size="24" letter-spacing="3">AUTO APPS  /  PRESENTATION</text>',
           f'<text x="64" y="170" fill="#f2f6fa" font-size="45" font-weight="bold">{escape(title)}</text>']
    for i, (head, lines) in enumerate(panels):
        x = 64 + i * 500
        accent = ['#52d7ca', '#83baff', '#ffc376'][i]
        out.extend([f'<rect x="{x}" y="250" width="472" height="350" rx="18" fill="#192b41" stroke="{accent}" stroke-width="2"/>',
                    f'<rect x="{x+24}" y="278" width="10" height="45" rx="5" fill="{accent}"/>',
                    f'<text x="{x+51}" y="311" fill="{accent}" font-size="28" font-weight="bold">{escape(head)}</text>'])
        for j, line in enumerate(lines):
            yy = 384 + j * 65
            out.extend([f'<circle cx="{x+38}" cy="{yy-8}" r="5" fill="{accent}"/>',
                        f'<text x="{x+56}" y="{yy}" font-size="26" fill="#f2f6fa">{escape(line)}</text>'])
    # Arrows represent logical progression only on causal diagrams; CPU A/B/C
    # is also a sequence, while other panels are intentionally just adjacent.
    if name in ('PARKING','GUARDIAN','TIMING','CPU','FALLBACK'):
        for x in (540,1040):
            out.append(f'<path d="M{x} 425 h20 m-9 -9 l9 9 -9 9" fill="none" stroke="#94a8be" stroke-width="3" stroke-linecap="round"/>')
    out.extend(['<rect x="64" y="660" width="1472" height="138" rx="16" fill="#20384d"/>',
                '<text x="92" y="705" font-size="22" fill="#52d7ca" font-weight="bold">KEY POINT</text>'])
    import textwrap
    for i,line in enumerate(textwrap.wrap(takeaway, 100)):
        out.append(f'<text x="92" y="746" dy="{i*35}" fill="#f2f6fa" font-size="27">{escape(line)}</text>')
    out.extend([f'<text x="64" y="861" font-size="19" fill="#94a8be">CONCEPTUAL ILLUSTRATION  /  {escape(name)}</text>', '</g></svg>'])
    return '\n'.join(out)+'\n'


def main():
    images = ROOT / 'docs/images'
    for slide in slide_sources():
        (images / ('presentation-' + slide[0].lower() + '.svg')).write_text(svg(slide))
if __name__ == '__main__':
    main()
