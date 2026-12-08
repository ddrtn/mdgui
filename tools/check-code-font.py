#!/usr/bin/env python3
"""Measure a code font with XeLaTeX; width equality is not visual acceptance."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unicodedata

FIXTURE = Path(__file__).resolve().parents[1] / 'tests/fixtures/pdf-code-font-shaping.tex'
SHAPES = ('regular', 'bold', 'italic', 'bolditalic')
CASES = [(shape, base, marks) for shape in SHAPES for base in ('x', 'я')
         for marks in ('̣́', '̣̒')]


def validate_family(family):
    if not family or family != family.strip() or len(family) > 120:
        raise ValueError('Specify a font family of 1–120 characters')
    if not all(char in ' ._-+' or unicodedata.category(char)[0] in 'LNM'
               for char in family):
        raise ValueError('Font families may contain letters, numbers, spaces and ._-+')
    return family


def parse_metrics(text, log):
    missing = {}
    active = None
    for line in log.splitlines():
        match = re.fullmatch(r'MDGUI-(BEGIN|END):([0-9]+)', line.strip())
        if match:
            active = int(match[2]) if match[1] == 'BEGIN' else None
        elif 'Missing character:' in line and active is not None:
            missing.setdefault(active, []).append(line.strip())
    rows = {}
    for line in text.splitlines():
        parts = line.split('|', 6)
        if len(parts) != 7 or not re.fullmatch(r'[0-9]+', parts[0]):
            raise ValueError('Malformed metric record')
        index = int(parts[0])
        if index in rows or not 0 <= index < len(CASES):
            raise ValueError('Duplicate or unknown metric row')
        if not all(re.fullmatch(r'-?[0-9]{1,10}', part) for part in parts[1:6]):
            raise ValueError('Malformed dimension')
        values = [int(part) for part in parts[1:6]]
        if any(abs(value) > 1073741823 for value in values) or not parts[6].strip():
            raise ValueError('Invalid dimension or missing actual font')
        base, whole, color, mixed_base, mixed = values
        shape, character, marks = CASES[index]
        differences = {'whole': whole - base, 'color': color - base,
                       'mixed': mixed - mixed_base}
        rows[index] = {'id': index, 'shape': shape, 'base': character, 'marks': marks,
                       'actual_font': parts[6], 'base_sp': base, 'whole_sp': whole,
                       'color_sp': color, 'mixed_base_sp': mixed_base, 'mixed_sp': mixed,
                       'advance_differences_sp': differences,
                       'missing_glyphs': missing.get(index, []),
                       'advance_matches_base': not missing.get(index) and not any(differences.values()),
                       'visual_alignment_verified': False}
    if set(rows) != set(range(len(CASES))):
        raise ValueError('Incomplete metric matrix')
    return [rows[index] for index in range(len(CASES))]


def write_report(path, data):
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(mode='w', encoding='utf-8', dir=path.parent,
                                         prefix='.report-', delete=False) as output:
            temporary = Path(output.name)
            json.dump(data, output, ensure_ascii=False, indent=2)
            output.write('\n')
        os.replace(temporary, path)
    finally:
        if temporary is not None and temporary.exists():
            temporary.unlink()


def font_warnings(log):
    # xcolor also logs "Model ... substituted"; those are not font substitutions.
    return [line for line in log.splitlines()
            if 'LaTeX Font Warning:' in line or 'Package fontspec Warning:' in line]


def probe(family, output, compiler='xelatex', timeout=60):
    validate_family(family)
    executable = shutil.which(compiler)
    if not executable:
        raise ValueError('XeLaTeX executable not found')
    if not 0 < timeout <= 600:
        raise ValueError('Timeout must be between 0 and 600 seconds')
    template = FIXTURE.read_text(encoding='utf-8')
    if template.count('MDGUI_FONT_FAMILY') != 1:
        raise ValueError('Unexpected diagnostic fixture')
    output = Path(output).absolute()
    output.mkdir()  # A previous report/PDF must never be overwritten.
    report_path = output / 'report.json'
    report = {'schema': 1, 'family': family, 'compiler': executable,
              'complete': False, 'rows': [], 'visual_alignment_verified': False}
    write_report(report_path, report)
    (output / 'probe.tex').write_text(template.replace('MDGUI_FONT_FAMILY', family),
                                     encoding='utf-8')
    command = [executable, '-no-shell-escape', '-halt-on-error', '-interaction=nonstopmode',
               '-output-directory=' + str(output), 'probe.tex']
    report['command'] = command
    try:
        result = subprocess.run(command, cwd=output, capture_output=True, timeout=timeout)
        (output / 'console.log').write_bytes(result.stdout + result.stderr)
        report['return_code'] = result.returncode
        if result.returncode:
            raise ValueError('XeLaTeX failed; inspect console.log')
        pdf = output / 'probe.pdf'
        with pdf.open('rb') as document:
            if document.read(5) != b'%PDF-':
                raise ValueError('Compiler did not produce a PDF')
        log = (output / 'probe.log').read_text(encoding='utf-8')
        report['rows'] = parse_metrics((output / 'probe.metrics').read_text(encoding='utf-8'), log)
        report['font_warnings'] = font_warnings(log)
        report['summary'] = {
            'measured': len(report['rows']),
            'advance_matches_base': sum(row['advance_matches_base'] for row in report['rows']),
            'missing_glyph_rows': sum(bool(row['missing_glyphs']) for row in report['rows'])}
        report['complete'] = True
    except (OSError, ValueError, UnicodeError, subprocess.TimeoutExpired) as error:
        report['error'] = str(error)
    finally:
        write_report(report_path, report)
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--font', required=True, help='Installed font family (not a file or TeX expression)')
    parser.add_argument('--output', type=Path, required=True, help='New directory for PDF, metrics and JSON')
    parser.add_argument('--xelatex', default='xelatex')
    parser.add_argument('--timeout', type=float, default=60)
    args = parser.parse_args(argv)
    try:
        report = probe(args.font, args.output, args.xelatex, args.timeout)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(json.dumps({'report': str(args.output / 'report.json'),
                      'complete': report['complete'], 'summary': report.get('summary'),
                      'error': report.get('error')}, ensure_ascii=False))
    return 0 if report['complete'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
