"""Print the two canonical Markdown guides using Python-Markdown and Chromium.

Install dependencies with 'python -m pip install Markdown PyMuPDF'. On Windows the script
discovers Chrome or Edge. Elsewhere pass --browser /path/to/chromium. For
Chinese text install Microsoft YaHei or Noto Sans CJK SC before rendering.
"""
import argparse
import base64
from pathlib import Path
import os
import re
import shutil
import subprocess
from tempfile import TemporaryDirectory

import markdown
import pymupdf


ROOT = Path(__file__).resolve().parents[1]
MANUAL = ROOT / 'docs' / 'manual'

CSS = """
@page {
  size:A4; margin:20mm 17mm 18mm;
  @top-left {content:'OpenMC Project Studio'; font:600 8pt Arial,sans-serif; color:#43616a}
  @top-right {content:'0.23.0'; font:8pt Arial,sans-serif; color:#43616a}
  @bottom-right {content:counter(page); font:600 9pt Arial,sans-serif; color:#126c72}
}
@page:first {@top-left {content:none} @top-right {content:none}}
* {box-sizing:border-box}
html {color:#223b45; font:11pt/1.46 'Segoe UI','Microsoft YaHei','Noto Sans CJK SC',sans-serif}
html:lang(zh-CN) {font-size:11.15pt;line-height:1.69}
body {margin:0;-webkit-print-color-adjust:exact; print-color-adjust:exact}
section+section {break-before:page}
h1,h2 {color:#113f4b; line-height:1.18; margin:0}
h1 {font-size:36pt;letter-spacing:-.04em;max-width:100%;padding:4mm 0}
.cover {border-top:2.5mm solid #13777a}
.cover>p:first-of-type {font-size:16pt;letter-spacing:.02em;color:#177579;margin-top:0}
.cover table {font-size:10pt}
.cover img {display:block;width:100%;height:auto}
h2 {font-size:22pt;border-top:1.3mm solid #16797a;border-bottom:.25mm solid #ccdedc;padding:5mm 0 4mm;margin-bottom:5mm;letter-spacing:-.025em}
.num {display:inline-block;font-size:12pt;color:#19777a;font-weight:650;vertical-align:middle;margin-right:3mm;letter-spacing:.035em}
p {margin:2.8mm 0}
strong {font-weight:650;color:#164955}
ol,ul {margin:3mm 0 4mm;padding-left:7mm}
li {padding-left:1mm;margin:0 0 2.15mm;break-inside:avoid}
li::marker {color:#176d72;font-weight:650}
table {width:100%;border-collapse:collapse;margin:4mm 0;font-size:10.2pt;line-height:1.43}
html:lang(zh-CN) table {line-height:1.56}
thead {display:table-header-group}
th {background:#e3f0ef;color:#154955;text-align:left;font-weight:650}
td,th {border-bottom:.2mm solid #cadcdd;padding:2.25mm 2.5mm;vertical-align:top}
td:first-child {min-width:33mm}
html:lang(en) #s13 table {table-layout:fixed}
html:lang(en) #s13 th:first-child {width:24%}
tr {break-inside:avoid}
a {color:#116967;text-decoration:underline;text-decoration-color:#85b5b3;text-underline-offset:2px;overflow-wrap:anywhere}
code {font:.91em 'Consolas','DejaVu Sans Mono',monospace;color:#204f5b;overflow-wrap:anywhere}
.cover em {display:block;margin-top:-1.5mm;color:#4d6971;font-size:9pt;font-style:normal}
"""


def browser_path(explicit):
    if explicit:
        return explicit
    for name in ('google-chrome', 'chromium', 'chromium-browser', 'msedge', 'chrome'):
        if found := shutil.which(name):
            return found
    for var in ('PROGRAMFILES', 'PROGRAMFILES(X86)', 'LOCALAPPDATA'):
        root = Path(os.environ.get(var, ''))
        for suffix in ('Google/Chrome/Application/chrome.exe', 'Microsoft/Edge/Application/msedge.exe'):
            if (root / suffix).is_file():
                return str(root / suffix)
    raise SystemExit('Set --browser to an installed Chromium browser.')


def render(guide, work, browser):
    language = guide.stem.split('.')[-1]
    source = guide.read_text(encoding='utf-8')
    # Section starts coincide with printed pages and with the stable links in Markdown.
    source = re.sub(r'^<a id="s\d+"></a>\s*$', '', source, flags=re.M)
    chunks = re.split(r'(?=^## )', source, flags=re.M)
    sections = []
    for i, chunk in enumerate(chunks):
        body = markdown.markdown(chunk, extensions=['tables', 'sane_lists'])
        body = re.sub(r'<h2>(\d\d)[　 ]+', r'<h2><span class="num">\1</span>', body)
        sections.append(f'<section id="s{i:02}" class="{"chapter" if i else "cover"}">{body}</section>')
    title = '用户操作手册' if language == 'zh-CN' else 'User Guide'
    image = base64.b64encode((MANUAL / 'assets' / 'water-sphere.svg').read_bytes()).decode()
    content = ''.join(sections).replace('src="assets/water-sphere.svg"',
                                         f'src="data:image/svg+xml;base64,{image}"')
    doc = f'''<!doctype html><html lang="{language}"><head><meta charset="utf-8">
<title>OpenMC Project Studio 0.23.0 · {title}</title>
<style>{CSS}</style></head><body>{content}</body></html>'''
    html = work / guide.with_suffix('.html').name
    html.write_text(doc, encoding='utf-8')
    target = work / guide.with_suffix('.pdf').name
    subprocess.run([browser, '--headless', '--disable-gpu', '--disable-extensions', '--no-first-run',
                    '--no-default-browser-check', '--no-pdf-header-footer', '--allow-file-access-from-files',
                    f'--user-data-dir={work / ("profile-" + language)}',
                    f'--print-to-pdf={target}', html.as_uri()], check=True, timeout=120)
    if not target.is_file() or not target.read_bytes().startswith(b'%PDF-'):
        raise RuntimeError(f'No PDF produced for {guide.name}')
    named_pdf = work / f'{language}-bookmarked.pdf'
    with pymupdf.open(target) as pdf:
        destinations = pdf.resolve_names()
        outline = [[1, f'OpenMC Project Studio · {title}', 1]]
        for number, heading in re.findall(r'^## (\d\d)[　 ]+(.+)$', source, re.M):
            outline.append([2, f'{number}  {heading}', destinations[f's{number}']['page'] + 1])
        pdf.set_toc(outline, collapse=0)
        pdf.save(named_pdf, garbage=4, deflate=True)
    shutil.copyfile(named_pdf, guide.with_suffix('.pdf'))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--browser')
    parser.add_argument('--language', choices=['en', 'zh-CN'])
    args = parser.parse_args()
    with TemporaryDirectory(prefix='openmc-studio-manuals-', ignore_cleanup_errors=True) as temp:
        for lang in ([args.language] if args.language else ['zh-CN', 'en']):
            render(MANUAL / f'User-Guide.{lang}.md', Path(temp), browser_path(args.browser))
