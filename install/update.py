#!/usr/bin/env python3
"""Gets the newest TAS Studio from GitHub and installs it over the old one (Linux, macOS). Started by update.sh.
--source FILE.zip = take this one instead of GitHub (tests)"""
import argparse, io, json, shutil, subprocess, sys, tempfile, urllib.request, zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = 'fartchicken579/smo-tas-studio'


def get(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'tas-studio-update'}), timeout=60) as r:
        return r.read()


def main():
    a = argparse.ArgumentParser()
    a.add_argument('--source')
    a = a.parse_args()
    print('TAS Studio updater\n')
    state = HERE / 'installed.txt'
    have = dict(x.split('=', 1) for x in state.read_text('utf-8').splitlines() if '=' in x) if state.exists() else {}
    new = ''
    try:
        if a.source:
            data = Path(a.source).read_bytes()
        else:
            c = json.loads(get(f'https://api.github.com/repos/{REPO}/commits/main'))
            new = c['sha']
            print('Newest version:', c['commit']['committer']['date'][:10], '-', c['commit']['message'].splitlines()[0])
            if new == have.get('build'):
                print('\nYou have the newest version already.')
                return
            print('Downloading ...')
            data = get(f'https://github.com/{REPO}/archive/{new}.zip')
    except (OSError, ValueError, KeyError) as e:
        sys.exit(f'GitHub can not be reached: {e}')
    with tempfile.TemporaryDirectory(prefix='tas-studio-') as d:
        zipfile.ZipFile(io.BytesIO(data)).extractall(d)
        root = next((p for p in Path(d).iterdir() if (p / 'install/install.py').exists() and (p / 'install/mod/exefs/subsdk4').exists()), None)
        if not root:
            sys.exit('The download is not complete. Nothing was changed, try again.')
        (HERE.parent / 'live').mkdir(exist_ok=True)  # an old version has none
        cmd = [sys.executable, str(root / 'install/install.py'), '--home', str(HERE.parent)]
        if have:
            cmd += ['--yes', '--version', have.get('version') or 'light'] + (['--eden', have['eden']] if have.get('eden') else [])
        else:
            print('This is the first update, so a few questions once more.')
        if subprocess.run(cmd).returncode:
            sys.exit('Not updated. The version you had is still there.')
        for f in root.iterdir():  # this folder too
            shutil.copytree(f, HERE.parent / f.name, dirs_exist_ok=True) if f.is_dir() else shutil.copyfile(f, HERE.parent / f.name)
        if new:
            state.write_text('\n'.join([x for x in state.read_text('utf-8').splitlines() if not x.startswith('build=')] + [f'build={new}']) + '\n', 'utf-8')
    print('\nUpdated. Your TASes and settings are untouched.')


main()
