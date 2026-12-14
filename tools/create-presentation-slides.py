#!/usr/bin/env python3
"""Regenerate the editable presentation illustrations and matching terminal slides.
No external dependencies. All diagrams are conceptual, never measured results.
"""
from pathlib import Path
from html import escape
import json

ROOT = Path(__file__).resolve().parents[1]
# Three panels per diagram; each panel has a heading, short fact lines, and
# a shared takeaway. The client renders the same panels as text.
SLIDES = [
    ('ARCHITECTURE', 'Mixed-criticality on a shared platform',
     [('ROOT', ['Engine + Sensors', 'Controller / Guardian', 'Local vehicle model']),
      ('QM', ['Multimedia service', 'Client / user intent', 'vSomeIP routing manager']),
      ('SHARED PLATFORM', ['Linux kernel + hardware', 'CPU, RAM and IPC', 'Resource dependencies'])],
     'Cooperation requires controlled dependencies; separation alone is not FFI.'),
    ('PARKING', 'Parking Assistant: controlled motion',
     [('QM: INTENT', ['Client requests REV', 'No speed authority', 'Rear camera display']),
      ('ROOT: DECISION', ['Sensors: range + motion', 'Controller limits speed', 'Latches protective stop']),
      ('ROOT: EXECUTION', ['Engine applies ceiling', 'Local motion + lease', 'Reports actual speed'])],
     'A repeated reverse request cannot clear the protective stop; forward clearance releases it.'),
    ('TIMING', 'CPU time is not elapsed time',
     [('RELEASE', ['Periodic job released', 'Release may be late', 'Deadline is absolute']),
      ('EXECUTION', ['On-CPU work budget', 'Off-CPU: wait / blocking', 'Runqueue if available']),
      ('OBSERVATION', ['Work threshold misses', 'Cycle deadline misses', 'Skipped jobs'])],
     'An available service can miss timing requirements. Worker timing is not end-to-end latency.'),
    ('GUARDIAN', 'Asymmetric control and independent fallback',
     [('QM: REQUEST', ['Application / agent', 'Proposes an action', 'May fail or overload']),
      ('ROOT: GUARDIAN', ['Validate / limit intent', 'Monitor feedback', 'Restrict resources']),
      ('ROOT: ENGINE', ['Enforce local limits', 'Renewed drive lease', 'Brake if lease expires'])],
     'An independent control path must itself be protected from interference; no certification claim.'),
    ('RESOURCES', 'Two kinds of configuration',
     [('WORKLOAD', ['Synthetic CPU budget', 'Allocated RAM', 'Shared mutex mode']),
      ('PLATFORM', ['CPUWeight (relative)', 'AllowedCPUs (mask)', 'MemoryMax (limit)']),
      ('CONTROL PATH', ['Local tuning grant', 'Root / QM agents', 'systemd + readback'])],
     'Demand is not allocation. Confirm effective settings before interpreting measurements.'),
    ('CPU', 'CPU interference: three controlled comparisons',
     [('A: BASELINE', ['Engine + MM on CPU 1', 'QM CPUWeight idle', '80 + 25 ms per 100 ms']),
      ('B: WEIGHT', ['Engine + MM on CPU 1', 'QM CPUWeight 31', 'Same work budgets']),
      ('C: ISOLATION', ['Engine CPU 1; MM CPU 0', 'QM CPUWeight 31', 'Same work budgets'])],
     'Three 30-second windows; compare measured counter deltas, not predicted improvements.'),
    ('MUTEX', 'Isolation does not remove shared dependencies',
     [('CPU 1: ENGINE', ['Own CPU budget', 'BLOCKING: wait for lock', 'TIMED: 50 ms budget']),
      ('SHARED MUTEX', ['One owner at a time', 'Cross-partition mapping', 'Wait / timeout telemetry']),
      ('CPU 0: MULTIMEDIA', ['Own CPU budget', 'May hold shared lock', 'BLOCKING in experiment'])],
     'A bounded wait may skip a job; neither a timeout nor CPU isolation proves FFI.'),
    ('DEPLOYMENT', 'AutoSD 10: communication and resource control',
     [('ROOT', ['Podman: Engine / Sensors', 'Podman: Controller', 'Native Root resource agent']),
      ('QM (qmc / crun)', ['Podman: Multimedia', 'vSomeIP router in QM', 'Native QM resource agent']),
      ('BOUNDARIES', ['Shared Unix-domain IPC', 'Restricted agent sockets', 'systemd + SELinux'])],
     'Root processes can survive QM loss; the shared SOME/IP route cannot.'),
    ('FALLBACK', 'Loss of QM: local drive lease',
     [('NORMAL', ['QM client sends intent', 'Controller renews lease', 'Engine reports motion']),
      ('FAULT', ['QM + router disappear', 'Renewals stop', 'Engine lease expires']),
      ('LOCAL RESPONSE', ['Simulated emergency brake', 'Standstill -> PARK', 'Inspect Root journal'])],
     'The isolated demo deliberately stops QM; valid fresh motion is required before fault injection.'),
    ('SUMMARY', 'From experiments to integration evidence',
     [('FUNCTION', ['Limit unsafe intent', 'Observe actual behavior', 'Define fallback']),
      ('PLATFORM', ['Measure interference', 'Change one variable', 'Check dependencies']),
      ('ENGINEERING', ['Compare captured results', 'Version load profiles', 'Rehearse on target'])],
     'Auto Apps explores mechanisms and limits. It is not a certified vehicle control system.'),
]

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
    for slide in SLIDES:
        (images / ('presentation-' + slide[0].lower() + '.svg')).write_text(svg(slide))
    # Keep the header self-contained so a packaged client needs no image viewer
    # or untrusted runtime file parser.
    q = lambda x: json.dumps(x, ensure_ascii=True)
    lines = ['// Generated by tools/create-presentation-slides.py; edit that source.', '#pragma once', '#include <array>', '#include <string>', 'namespace presentation {',
             'struct Panel { const char *heading; std::array<const char *,3> lines; };',
             'struct Slide { const char *id; const char *title; std::array<Panel,3> panels; const char *takeaway; };',
             'inline const Slide *slide(const std::string &key) {', '    static const Slide slides[] = {']
    for name,title,panels,tip in SLIDES:
        panel_code = ', '.join('Panel{' + q(h) + ',{{' + ', '.join(map(q,l)) + '}}}' for h,l in panels)
        lines.append('        {' + q('SLIDE:'+name) + ', ' + q(title) + ', {{' + panel_code + '}}, ' + q(tip) + '},')
    lines.extend(['    };', '    for(const auto &s:slides) if(key==s.id) return &s;', '    return nullptr;', '}', '} // namespace presentation'])
    (ROOT / 'presentation-slides.hpp').write_text('\n'.join(lines)+'\n')

if __name__ == '__main__':
    main()
