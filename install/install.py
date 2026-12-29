#!/usr/bin/env python3
"""Installs TAS Studio into Eden on Linux and macOS. Started by install.sh and uninstall.sh. Needs nothing but Python 3.
usage: install.py [--eden FOLDER] [--version normal|light] [--yes] [--remove]
FOLDER = the 'user' folder of a portable Eden, or the folder it is in. Without it the usual places are looked through."""
import argparse, json, os, re, shutil, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
TITLE = '0100000000010000'  # Super Mario Odyssey


def stop(text):
    print('\n' + text)
    sys.exit(1)


# ---- Eden's settings files, read as latin-1 so that every byte stays as it is
def read(file):
    return file.read_bytes().decode('latin-1') if file.exists() else ''


def write(file, text):
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_bytes(text.encode('latin-1'))


def part(text, section):  # where the lines of a section begin and end
    head = re.search(r'^\[' + re.escape(section) + r'\][^\n]*(\n|\Z)', text, re.M)
    if not head:
        return None
    after = re.compile(r'^\[', re.M).search(text, head.end())
    return head.end(), after.start() if after else len(text)


def get(text, section, key):
    at = part(text, section)
    line = at and re.search('^' + re.escape(key) + r'=([^\r\n]*)', text[at[0]:at[1]], re.M)
    return line.group(1) if line else None


def put(text, section, key, value):  # None = take the line out
    end = '\r\n' if '\r\n' in text else '\n'
    at = part(text, section)
    if not at:
        if value is None:
            return text
        return text + (end if text and not text.endswith('\n') else '') + f'[{section}]{end}{key}={value}{end}'
    body = text[at[0]:at[1]]
    new = '' if value is None else f'{key}={value}{end}'
    line = re.search('^' + re.escape(key) + r'=[^\n]*(\n|\Z)', body, re.M)
    body = body[:line.start()] + new + body[line.end():] if line else new + body
    before = text[:at[0]]
    if new and not before.endswith('\n'):
        before += end
    return before + body + text[at[1]:]


# ---- where Eden keeps its things (src/common/fs/path_util.cpp in Eden)
def places(given):
    home = Path.home()
    found = []

    def look(name, data, config):
        if (config / 'qt-config.ini').exists() and all(config != f[2] for f in found):
            found.append((name, data, config))

    if given:
        p = Path(given).expanduser().resolve()
        p = p.parent if p.is_file() else p
        look(str(p), p, p / 'config')
        look(str(p / 'user'), p / 'user', p / 'user' / 'config')
        return found
    data = Path(os.environ.get('XDG_DATA_HOME') or home / '.local/share')
    config = Path(os.environ.get('XDG_CONFIG_HOME') or home / '.config')
    look('Eden (usual place)', data / 'eden', config / 'eden')
    if (home / '.var/app').is_dir():
        for app in sorted((home / '.var/app').iterdir()):
            look(f'Eden (Flatpak {app.name})', app / 'data/eden', app / 'config/eden')
    look('Eden (portable, in this folder)', Path.cwd() / 'user', Path.cwd() / 'user' / 'config')
    return found


def running():
    if sys.platform == 'darwin':
        names = subprocess.run(['ps', '-axco', 'comm'], capture_output=True, text=True).stdout.split('\n')
        return any(n.strip().lower().startswith('eden') for n in names)
    for p in Path('/proc').glob('[0-9]*/comm'):
        try:
            if p.read_text().strip().lower().startswith('eden'):
                return True
        except OSError:
            pass
    return False


def memory():  # GB
    try:
        if sys.platform == 'darwin':
            return round(int(subprocess.run(['sysctl', '-n', 'hw.memsize'], capture_output=True, text=True).stdout) / 1024 ** 3)
        return round(int(re.search(r'MemTotal:\s*(\d+)', Path('/proc/meminfo').read_text()).group(1)) / 1024 / 1024)
    except (OSError, AttributeError, ValueError):
        return 0


def ask(text):
    try:
        return input(text).strip()
    except EOFError:
        return ''


def main():
    a = argparse.ArgumentParser(description='TAS Studio for Super Mario Odyssey 1.0.0')
    a.add_argument('--eden', help="folder of a portable Eden (the one that has 'user' in it)")
    a.add_argument('--version', choices=('normal', 'light'))
    a.add_argument('--yes', action='store_true', help='no questions')
    a.add_argument('--home', help='the folder that is kept (updater)')
    a.add_argument('--remove', action='store_true', help='take TAS Studio out again')
    a = a.parse_args()
    print('TAS Studio for Super Mario Odyssey 1.0.0\n')

    found = places(a.eden)
    if not found:
        stop('No Eden settings found' + (f' in {a.eden}' if a.eden else '') + '.\n'
             'Start Eden once, set it up until Super Mario Odyssey runs, close it, then try again.\n'
             "For a portable Eden, give the folder that has 'user' in it:\n  bash install.sh --eden /path/to/that/folder")
    pick = found[0]
    if len(found) > 1:
        if a.yes:
            stop('More than one Eden found, say which one with --eden.')
        for i, f in enumerate(found, 1):
            print(f'  {i}  {f[0]}')
        n = ask('Which one? Type its number: ')
        if not n.isdigit() or not 1 <= int(n) <= len(found):
            stop('Nothing was changed.')
        pick = found[int(n) - 1]
    if running():
        stop('Eden is still running. Close it and start this again.')
    data, config = pick[1], pick[2]
    ini, game = config / 'qt-config.ini', config / 'custom' / f'{TITLE}.ini'
    text = read(ini)

    def folder(key, usual):
        v = (get(text, 'Data%20Storage', key) or get(text, 'Data Storage', key) or '').strip('"')
        return Path(v) if v and Path(v).is_dir() else data / usual

    load, sd = folder('load_directory', 'load') / TITLE, folder('sdmc_directory', 'sdmc')
    mod, aside = load / 'TAS Studio', data / 'TAS Studio - other mods'
    note = mod / 'installed.json'
    print(f'Eden:     {pick[0]}\nMod:      {mod}\nSD card:  {sd}\n')
    old = json.loads(note.read_text('utf-8-sig')) if note.exists() else None

    def restore():
        for c in old['changes']:
            t = read(Path(c['file']))
            if get(t, c['section'], c['key']) == c['set']:  # changed by you since: left alone
                write(Path(c['file']), put(t, c['section'], c['key'], c['was']))

    if a.remove:
        if not old:
            stop('TAS Studio is not installed in this Eden.')
        restore()
        for n in old['aside']:
            if (aside / n).exists() and not (load / n).exists():
                shutil.move(str(aside / n), str(load / n))
        for f in (mod / 'exefs/subsdk4', mod / 'exefs/main.npdm', note):
            if f.exists():
                f.unlink()
        for f in (mod / 'exefs', mod):
            if f.is_dir() and not any(f.iterdir()):
                f.rmdir()
        print(f'TAS Studio is out. Your settings and other mods are back as they were.\nYour TASes are still in {sd / "smo/tas/studio"}')
        return

    version = a.version
    if not version:
        ram = memory()
        version = 'normal' if ram >= 24 else 'light'
        if ram:
            print(f'This PC has {ram} GB of RAM.')
        if 0 < ram < 15:
            print('That is less than the 16 GB TAS Studio needs. It will probably be very slow or crash.')
        print('  1  Normal  goes back about 350 frames, needs about 11 GB\n  2  Light   goes back about 20 frames,  needs about 9 GB (savestates work the same)')
        if not a.yes:
            version = {'1': 'normal', '2': 'light'}.get(ask(f'Type 1 or 2, or just press Enter for {version}: '), version)

    # LunaKit and others that use the same slot can not run at the same time
    moved = list(old['aside']) if old else []
    others = [d for d in sorted(load.iterdir()) if d.name != 'TAS Studio' and (d / 'exefs/subsdk4').exists()] if load.is_dir() else []
    if others:
        print('\nThese mods can not run together with TAS Studio: ' + ', '.join(d.name for d in others))
        print('They are moved aside, not deleted. uninstall.sh puts them back.')
        for d in others:
            if (aside / d.name).exists():
                stop(f'There is already a mod named {d.name} in {aside}. Move one of them away first.')
        if not a.yes and ask('Press Enter to go on, or type N to stop: ').lower().startswith('n'):
            stop('Nothing was changed.')
        aside.mkdir(parents=True, exist_ok=True)
        for d in others:
            shutil.move(str(d), str(aside / d.name))
            moved.append(d.name)

    (mod / 'exefs').mkdir(parents=True, exist_ok=True)
    for f in ('subsdk4', 'main.npdm'):
        shutil.copyfile(HERE / 'mod/exefs' / f, mod / 'exefs' / f)
    shutil.copytree(HERE / 'sdmc', sd, dirs_exist_ok=True)
    keep = Path(a.home) if a.home else HERE.parent
    if (keep / 'live').is_dir():  # so that live.sh knows where the scripts go
        (keep / 'live/where.txt').write_text(str(sd), 'utf-8')

    if old:
        restore()
    else:
        shutil.copyfile(ini, ini.with_name(ini.name + '.before-tas-studio'))
    keys = 'Shortcuts\\Main%20Window\\{}\\KeySeq'
    wanted = [(ini, 'Controls', 'keyboard_enabled', 'true'), (ini, 'Controls', 'mouse_enabled', 'true'),
              (ini, 'Controls', 'player_1_connected', 'true')]  # the second controller, for two player TASes (Eden counts from 0)
    wanted += [(ini, 'UI', keys.format(k), '') for k in ('Toggle%20Turbo%20Speed', 'Direct%20Connect%20to%20Room', 'Toggle%20Performance%20Overlay')]
    wanted = [w for f, s, k, v in wanted for w in ((f, s, k, v), (f, s, k + '\\default', 'false'))]
    wanted += [(game, 'Core', 'memory_layout_mode', '1' if version == 'light' else '2'),  # 6 or 8 GB for the game, only for Super Mario Odyssey
               (game, 'Core', 'memory_layout_mode\\default', 'false'), (game, 'Core', 'memory_layout_mode\\use_global', 'false')]
    changes = []
    for f, s, k, v in wanted:
        t = read(f)
        changes.append({'file': str(f), 'section': s, 'key': k, 'was': get(t, s, k), 'set': v})
        write(f, put(t, s, k, v))
    note.write_text(json.dumps({'version': version, 'aside': moved, 'changes': changes}, indent=1), 'utf-8')
    state = keep / 'install/installed.txt'  # update.sh uses the same Eden and version again
    build = [x for x in state.read_text('utf-8').splitlines() if x.startswith('build=')] if state.exists() else []
    state.write_text('\n'.join([f'eden={pick[2].parent if a.eden else ""}', f'version={version}'] + build) + '\n', 'utf-8')
    print(f'\nDone, TAS Studio ({version}) is installed.\nStart Super Mario Odyssey in Eden, load your save, then press Tab.')


main()
