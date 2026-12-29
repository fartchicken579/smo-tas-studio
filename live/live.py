#!/usr/bin/env python3
"""Live scripts for TAS Studio: watches a .tsv file or a Google Sheet, turns every change into a .stas and gives it to the game.
usage: live.py <file.tsv or Google Sheets link> [--name NAME] [--sd EDEN_SDMC_FOLDER] [--tool tsv-tas.py] [--once]
Needs Python 3 and the stas-dev version of Xiivler's TSV-TAS-2 (tsv-tas.py), which it offers to download the first time."""
import argparse, os, re, subprocess, sys, tempfile, time, urllib.error, urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOL = 'https://raw.githubusercontent.com/Xiivler/TSV-TAS-2/stas-dev/tsv-tas.py'  # the stas-dev branch: main still writes an older format


def say(text):
    print(time.strftime('%H:%M:%S  ') + text, flush=True)


def ask(text):
    try:
        return input(text).strip().strip('"')
    except EOFError:
        return ''


def get(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'tas-studio-live', 'Cache-Control': 'no-cache'}), timeout=20) as r:
        return r.headers.get_content_type(), r.read()


def sheet(link):  # the address that gives one tab of a Google Sheet as .tsv
    m = re.search(r'/spreadsheets/d/([\w-]+)', link)
    if not m:
        return None
    g = re.search(r'[#&?]gid=(\d+)', link)
    return f'https://docs.google.com/spreadsheets/d/{m.group(1)}/export?format=tsv&gid={g.group(1) if g else 0}'


def find_sd(given):
    note = HERE / 'where.txt'  # written by the installer
    p = given or (note.read_text('utf-8-sig').strip() if note.exists() else '')
    while not p or not Path(p).is_dir():
        if p:
            print('Not a folder:', p)
        p = ask("Eden's sdmc folder (in Eden: File, Open Eden Folders): ")
        if not p:
            sys.exit('No folder, nothing to do.')
        if Path(p).is_dir():
            note.write_text(p, 'utf-8')
    return Path(p)


def find_tool(given):
    p = Path(given).resolve() if given else HERE / 'tsv-tas.py'
    if p.exists():
        return p
    if given:
        sys.exit(f'Not found: {p}')
    print("Your script has to be converted with Xiivler's TSV-TAS-2, which is not part of TAS Studio.")
    if ask(f'Download it now from {TOOL} ? (y/n) ').lower() not in ('y', 'yes'):
        sys.exit(f'Then put tsv-tas.py into {HERE} yourself.')
    p.write_bytes(get(TOOL)[1])
    return p


def convert(tool, data, out):  # returns what went wrong, or ''
    with tempfile.TemporaryDirectory() as d:
        a, b = Path(d) / 'script.tsv', Path(d) / 'script.stas'
        a.write_bytes(data)
        r = subprocess.run([sys.executable, str(tool), '-s', str(a), str(b)], capture_output=True, text=True, errors='replace', stdin=subprocess.DEVNULL, cwd=d)
        if r.returncode or not b.exists() or b.stat().st_size < 60:
            lines = [x for x in (r.stderr + r.stdout).strip().splitlines() if x.strip()]
            return lines[-1] if lines else 'the converter gave nothing back'
        new = b.read_bytes()
    if new[:4] != b'STAS':
        return f'{tool} writes an old format. Get tsv-tas.py from the stas-dev branch of TSV-TAS-2 (delete this one and start again).'
    if out.exists() and out.read_bytes() == new:
        return ''
    part = out.with_name(out.name + '.part')  # the game never sees half a file
    part.write_bytes(new)
    for _ in range(20):
        try:
            os.replace(part, out)
            return ''
        except PermissionError:  # the game is reading it right now
            time.sleep(.1)
    return 'the game keeps the old file open'


def main():
    a = argparse.ArgumentParser(description='Live scripts for TAS Studio')
    a.add_argument('script', nargs='?', help='a .tsv file or a Google Sheets link')
    a.add_argument('--name', help='name in the game')
    a.add_argument('--sd', help="Eden's sdmc folder")
    a.add_argument('--tool', help='tsv-tas.py of TSV-TAS-2')
    a.add_argument('--once', action='store_true', help='convert once and stop')
    a = a.parse_args()
    what = a.script or ask('Your .tsv file (drag it in here) or a Google Sheets link: ')
    link = sheet(what)
    file = None if link else Path(what)
    if not link and not (what and file.is_file()):
        sys.exit(f'Not a file and not a Google Sheets link: {what}')
    sd, tool = find_sd(a.sd), find_tool(a.tool)
    name = a.name or (ask('Name for it in the game: ') if link else file.stem) or 'live'
    name = re.sub(r'[^\w-]+', '_', name, flags=re.ASCII).strip('_')[:50] or 'live'
    out = sd / 'smo/tas/scripts' / (name + '.stas')
    out.parent.mkdir(parents=True, exist_ok=True)
    seen, trouble, first = None, '', True
    while True:
        wrong, data = '', None
        try:
            if link:
                kind, data = get(link)
                if kind != 'text/tab-separated-values':
                    wrong, data = 'Google does not give the sheet out. Share it as "Anyone with the link", viewer is enough.', None
            else:
                data = file.read_bytes()
        except urllib.error.HTTPError as e:
            wrong = f'Google says {e.code}. Is the sheet shared as "Anyone with the link"?' if e.code in (401, 403, 404, 410) else f'Google says {e.code}, trying again.'
        except (OSError, ValueError) as e:
            wrong = f'Could not read it: {e}'
        if data is not None and data != seen:
            if not data.strip():
                wrong = 'It is empty.'
            else:
                wrong = convert(tool, data, out)
                if wrong:
                    wrong = 'Not taken: ' + wrong
                else:
                    say(f'Ready as {out.name}' if first else 'Change sent to the game')
                    if first and not a.once:
                        print(f'\nIn the game: Tab, Open, {out.name}. Then edit and save here, the game follows. Leave this window open, Ctrl C ends it.\n', flush=True)
                    first, trouble = False, ''
            seen = data
        if wrong and wrong != trouble:
            say(wrong)
        trouble = wrong or trouble if data == seen else wrong
        if a.once:
            sys.exit(1 if wrong else 0)
        time.sleep(3 if link else .3)


try:
    main()
except KeyboardInterrupt:
    print('Ended.')
