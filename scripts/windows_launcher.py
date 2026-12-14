#!/usr/bin/env python3
"""Peanuts Native's Windows game library and launcher."""

import argparse
import json
import os
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / 'dm/tools'))
import windows_library as library

LANGUAGES = ('System default', 'en-US', 'en-GB', 'ja', 'zh-Hans', 'zh-Hant', 'ko', 'fr', 'fr-CA',
             'de', 'it', 'es', 'es-419', 'nl', 'pt', 'pt-BR', 'ru', 'pl', 'th')
DEFAULT_HOST = Path(tempfile.gettempdir()) / 'banana-native-arm64' / 'PeanutsNative-D3D12-Preview.exe'
FIELDS = (
    ('work', 'Game data folder', 'folder'),
    ('dlc', 'Additional DLC folder', 'folder'),
    ('fonts', 'Shared fonts folder', 'folder'),
    ('shaders', 'Shader folder (optional)', 'folder'),
    ('shader_info', 'Shader metadata library', 'file'),
    ('save', 'Save folder', 'folder'),
)
CONSOLE_FIELDS = (
    ('keys', 'Console keys file', (('Keys file', '*.keys'), ('All files', '*.*'))),
    ('firmware', 'Switch firmware ZIP', (('Firmware ZIP', '*.zip'),)),
    ('importer', 'Peanuts importer', (('Executable', '*.exe'),)),
)


class Launcher:
    def __init__(self, root, state_file, host, importer=None):
        self.root, self.state_file = root, state_file
        self.state = json.loads(state_file.read_text(encoding='utf-8')) if state_file.is_file() else {'games': []}
        self.host = tk.StringVar(value=str(host or self.state.get('host') or DEFAULT_HOST))
        self.games = self.state['games']
        self.index = None
        self.bridge = None
        self.bridge_generation = 0
        self.previous_pad = 0
        self.process = None
        self.reading = False
        self.inbox = queue.Queue()
        self.fields = {key: tk.StringVar() for key, _, _ in FIELDS}
        self.console = {key: tk.StringVar(value=self.state.get('console', {}).get(key, ''))
                        for key, _, _ in CONSOLE_FIELDS}
        if importer:
            self.console['importer'].set(str(importer.resolve()))
        self.language = tk.StringVar(value=LANGUAGES[0])
        self.mode = tk.StringVar(value='handheld')
        self.version = tk.StringVar(value='0')
        self.realtime = tk.BooleanVar(value=False)
        self.realtime_versions = set()
        self.title = tk.StringVar(value='Game library')
        self.source = tk.StringVar()
        self.status = tk.StringVar(value='Add a game file or dump folder.')
        self.create_window()
        self.refresh_library(0 if self.games else None)
        self.start_bridge()
        self.root.after(25, self.events)

    def create_window(self):
        self.root.title('Peanuts Native')
        self.root.geometry('1080x700')
        self.root.minsize(880, 655)
        self.root.configure(bg='#131b21')
        self.root.protocol('WM_DELETE_WINDOW', self.close)
        style = ttk.Style(self.root)
        style.theme_use('clam')
        style.configure('.', background='#202c33', foreground='#f1f7f5', font=('Segoe UI', 11))
        style.configure('TFrame', background='#202c33')
        style.configure('TButton', padding=(13, 7), background='#33454d')
        style.map('TButton', background=[('focus', '#356950'), ('active', '#457959')],
                  foreground=[('disabled', '#a1aaa7')])
        style.configure('TEntry', fieldbackground='#152128')
        style.configure('TCombobox', fieldbackground='#152128')
        style.map('TCombobox', fieldbackground=[('readonly', '#152128')])
        style.configure('Title.TLabel', font=('Segoe UI Semibold', 24), foreground='#d4f89a')
        style.configure('Heading.TLabel', font=('Segoe UI Semibold', 17))
        style.configure('TNotebook.Tab', padding=(16, 9))
        style.map('TNotebook.Tab', background=[('selected', '#356950')])

        shell = ttk.Frame(self.root, padding=18)
        shell.pack(fill='both', expand=True, padx=12, pady=12)
        header = ttk.Frame(shell)
        header.pack(fill='x', pady=(0, 12))
        ttk.Label(header, text='Peanuts Native', style='Title.TLabel').pack(side='left')
        ttk.Button(header, text='Add dump folder', command=lambda: self.add(True)).pack(side='right', padx=(8, 0))
        ttk.Button(header, text='Add game files', command=lambda: self.add(False)).pack(side='right')
        ttk.Label(shell, textvariable=self.status, wraplength=950).pack(side='bottom', anchor='w', pady=(10, 0))

        content = ttk.Frame(shell)
        content.pack(fill='both', expand=True)
        nav = ttk.Frame(content, padding=(0, 0, 14, 0))
        nav.pack(side='left', fill='y')
        ttk.Label(nav, text='Library', style='Heading.TLabel').pack(anchor='w', pady=(0, 10))
        self.game_list = tk.Listbox(nav, bg='#152128', fg='#f1f7f5', selectbackground='#356950',
                                    selectforeground='#ffffff', highlightcolor='#d4f89a', highlightthickness=2,
                                    font=('Segoe UI', 12), width=27, exportselection=False, activestyle='none')
        self.game_list.pack(fill='both', expand=True)
        self.game_list.bind('<<ListboxSelect>>', self.select_game)
        self.game_list.bind('<Double-Button-1>', lambda _: self.action('launch'))

        right = ttk.Frame(content)
        right.pack(side='left', fill='both', expand=True)
        ttk.Label(right, textvariable=self.title, style='Heading.TLabel').pack(anchor='w')
        ttk.Label(right, textvariable=self.source, wraplength=620).pack(anchor='w', pady=(4, 12))
        footer = ttk.Frame(right)
        footer.pack(side='bottom', fill='x', pady=(10, 0))
        self.realtime_box = ttk.Checkbutton(footer, text='Real-time 60 Hz (experimental)', variable=self.realtime)
        self.version.trace_add('write', self.update_realtime)
        self.play = ttk.Button(footer, text='Play', command=lambda: self.action('launch'))
        self.play.pack(side='right')
        self.prepare = ttk.Button(footer, text='Prepare', command=lambda: self.action('prepare'))
        self.prepare.pack(side='right', padx=8)
        self.tabs = ttk.Notebook(right)
        self.tabs.pack(fill='both', expand=True)
        game = ttk.Frame(self.tabs, padding=13)
        preferences = ttk.Frame(self.tabs, padding=13)
        output = ttk.Frame(self.tabs, padding=13)
        self.tabs.add(game, text='Game')
        self.tabs.add(preferences, text='Settings')
        self.tabs.add(output, text='Activity')
        game.columnconfigure(1, weight=1)
        preferences.columnconfigure(1, weight=1)
        self.version_box = self.choice(game, 0, 'Version', self.version, ('0',))
        self.choice(game, 1, 'Language', self.language, LANGUAGES)
        self.choice(game, 2, 'Console mode', self.mode, ('handheld', 'docked'))
        for row, (key, label, kind) in enumerate(FIELDS, start=3):
            self.path_row(game, row, label, self.fields[key], kind)
        self.path_row(preferences, 0, 'Windows ARM64 host', self.host, 'file', self.start_bridge)
        for row, (key, label, filetypes) in enumerate(CONSOLE_FIELDS, 1):
            self.path_row(preferences, row, label, self.console[key], 'file', filetypes=filetypes)
        ttk.Button(preferences, text='Select firmware folder', command=self.pick_firmware_folder).grid(
            row=4, column=1, sticky='w', pady=5)
        ttk.Label(preferences, text='Direction pad to navigate, A to select, B to return, L / R to switch tabs.',
                  wraplength=360).grid(row=5, column=0, columnspan=3, sticky='w', pady=16)
        self.log = tk.Text(output, bg='#152128', fg='#edf6ee', insertbackground='white',
                           font=('Consolas', 10), state='disabled', wrap='word', height=10, takefocus=False)
        self.log.pack(fill='both', expand=True)

        self.root.bind_all('<Return>', self.accept)
        self.root.bind_all('<Escape>', self.back)

    def choice(self, frame, row, label, variable, options):
        ttk.Label(frame, text=label).grid(row=row, column=0, sticky='w', padx=(0, 12), pady=5)
        selector = ttk.Combobox(frame, textvariable=variable, values=options, state='readonly')
        selector.grid(row=row, column=1, columnspan=2, sticky='ew', pady=5)
        return selector

    def path_row(self, frame, row, label, variable, kind, changed=None, filetypes=None):
        ttk.Label(frame, text=label).grid(row=row, column=0, sticky='w', padx=(0, 12), pady=5)
        entry = ttk.Entry(frame, textvariable=variable)
        entry.grid(row=row, column=1, sticky='ew', pady=5)

        def browse():
            pick = filedialog.askdirectory if kind == 'folder' else filedialog.askopenfilename
            options = {'filetypes': filetypes} if filetypes else {}
            selected = pick(parent=self.root, title=label, **options)
            if selected:
                variable.set(selected)
                if changed:
                    changed()

        ttk.Button(frame, text='Browse', command=browse).grid(row=row, column=2, padx=(8, 0))

    def pick_firmware_folder(self):
        folder = filedialog.askdirectory(parent=self.root, title='Select a firmware folder')
        if folder:
            self.console['firmware'].set(folder)

    def console_settings(self):
        return {key: value.get().strip() for key, value in self.console.items()}

    def add(self, folder):
        if self.reading or self.process is not None:
            return
        if folder:
            selected = filedialog.askdirectory(parent=self.root, title='Select a game dump folder')
            paths = [Path(selected).resolve()] if selected else []
        else:
            selected = filedialog.askopenfilenames(
                parent=self.root, title='Select a game and any update or add-on files',
                filetypes=(('Game files', ('*.xci', '*.nsp', '*.nsz', '*.xcz', '*.nup')),
                           ('Switch archives', ('*.xci', '*.nsp', '*.nsz', '*.xcz')), ('NUP package', '*.nup')))
            paths = list(dict.fromkeys(Path(path).resolve() for path in selected))
        if not paths:
            return
        archives = not folder and not any(path.suffix.lower() == '.nup' for path in paths)
        if not archives and len(paths) != 1:
            self.fail('Select one NUP package, or select the Switch archives for one game.')
            return
        console, host = self.console_settings(), self.host.get().strip()
        if archives and not console['keys']:
            self.tabs.select(1)
            self.fail('Select your console keys file in Settings, then add the game files.')
            return
        self.reading = True
        self.buttons()
        self.status.set('Reading game metadata…')

        def read():
            try:
                info = library.inspect_archives(paths, console, host) if archives else library.inspect(paths[0])
                self.inbox.put(('add', paths[0], info, paths if archives else ()))
            except (ValueError, OSError, library.pack_dump.Error) as error:
                self.inbox.put(('add-error', str(error)))

        threading.Thread(target=read, daemon=True).start()

    def add_game(self, path, info, archives=()):
        self.capture()
        selected = [str(archive) for archive in archives]
        for index, game in enumerate(self.games):
            if (selected and set(game.get('archives', ())) == set(selected)
                    or not selected and Path(game['source']) == path):
                version, mode = game.get('version', 0), game.get('mode', info['mode'])
                game.update(info, version=version if version in info['versions'] else max(info['versions']), mode=mode)
                self.refresh_library(index)
                self.persist()
                return
        work = library.default_work(path, info['id'])
        entry = {**info, 'source': str(path), 'work': str(work), 'version': max(info['versions'])}
        if selected:
            entry['archives'] = selected
        self.games.append(entry)
        self.refresh_library(len(self.games) - 1)
        self.status.set(f'{info["name"]} · {info["dlc_count"]} included add-ons')
        self.persist()

    def refresh_library(self, index):
        self.game_list.delete(0, 'end')
        for game in self.games:
            self.game_list.insert('end', game['name'])
        if index is not None:
            self.game_list.selection_set(index)
            self.game_list.activate(index)
        self.show_game(index)
        self.game_list.focus_set()

    def select_game(self, _event=None):
        selection = self.game_list.curselection()
        if selection and selection[0] != self.index:
            self.capture()
            self.show_game(selection[0])

    def show_game(self, index):
        self.index = index
        game = self.games[index] if index is not None else {}
        self.title.set(game.get('name', 'Game library'))
        self.source.set(game.get('source', ''))
        for key, var in self.fields.items():
            var.set(game.get(key, ''))
        self.version_box.configure(values=tuple(str(v) for v in game.get('versions', [0])))
        self.realtime_versions = library.realtime_versions(game.get('id'))
        self.realtime.set(bool(game.get('realtime')))
        self.version.set(str(game.get('version', 0)))
        self.language.set(game.get('language') or LANGUAGES[0])
        self.mode.set(game.get('mode', 'handheld'))
        if game and self.process is None:
            work = Path(game['work']) if game.get('work') else library.default_work(Path(game['source']), game['id'])
            ready = work / 'windows-build.json'
            self.status.set('Game data is prepared.' if ready.is_file() else 'Prepare this game to build its Windows data.')
        self.buttons()

    def update_realtime(self, *_):
        if self.version.get() in self.realtime_versions:
            self.realtime_box.pack(side='left')
        else:
            self.realtime_box.pack_forget()

    def capture(self):
        if self.index is None:
            return
        game = self.games[self.index]
        game.update({key: var.get().strip() for key, var in self.fields.items()})
        game.update(version=int(self.version.get()), mode=self.mode.get(), realtime=self.realtime.get(),
                    language='' if self.language.get() == LANGUAGES[0] else self.language.get())

    def persist(self):
        self.capture()
        self.state['host'] = self.host.get().strip()
        self.state['console'] = self.console_settings()
        library.save_json(self.state_file, self.state)

    def buttons(self):
        for button in (self.prepare, self.play):
            button.configure(state='normal' if self.index is not None and self.process is None and not self.reading else 'disabled')

    def write_log(self, line):
        self.log.configure(state='normal')
        self.log.insert('end', line)
        self.log.see('end')
        self.log.configure(state='disabled')

    def action(self, command):
        if self.index is None or self.process is not None or self.reading:
            return
        self.capture()
        game = dict(self.games[self.index])
        work = Path(game['work']) if game['work'] else library.default_work(Path(game['source']), game['id'])
        host = Path(self.host.get()).resolve()
        try:
            self.persist()
            request = json.dumps({'game': game, 'console': self.console_settings()})
            args = [sys.executable, '-X', 'utf8', '-u', str(REPO / 'dm/tools/windows_library.py'),
                    command, '-', str(work), '--host', str(host)]
            self.process = subprocess.Popen(args, cwd=REPO, stdin=subprocess.PIPE,
                                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                            text=True, encoding='utf-8', errors='replace',
                                            creationflags=subprocess.CREATE_NO_WINDOW)
        except (OSError, ValueError, KeyError) as error:
            self.fail(str(error))
            return
        self.buttons()
        self.status.set(f'{"Preparing" if command == "prepare" else "Checking game data and shaders for"} {game["name"]}…')
        self.tabs.select(2)

        def read(process):
            try:
                with process.stdin:
                    process.stdin.write(request)
            except BrokenPipeError:
                pass
            for line in process.stdout:
                self.inbox.put(('log', line))
            process.stdout.close()
            self.inbox.put(('done', command, process.wait()))

        threading.Thread(target=read, args=(self.process,), daemon=True).start()

    def start_bridge(self):
        if self.bridge and self.bridge.poll() is None:
            self.bridge.terminate()
        self.bridge_generation += 1
        self.previous_pad = 0
        host = Path(self.host.get()).resolve()
        if not host.is_file():
            return
        try:
            self.bridge = subprocess.Popen([str(host), '--launcher-input', str(os.getpid())], stdout=subprocess.PIPE,
                                           stderr=subprocess.DEVNULL, text=True, creationflags=subprocess.CREATE_NO_WINDOW)
        except OSError as error:
            self.write_log(f'Controller navigation unavailable: {error}\n')
            return

        def read(process, generation):
            for line in process.stdout:
                if line.strip().isdigit():
                    self.inbox.put(('pad', generation, int(line)))
            process.stdout.close()
            process.wait()

        threading.Thread(target=read, args=(self.bridge, self.bridge_generation), daemon=True).start()
        self.persist()

    def accept(self, _event=None):
        widget = self.root.focus_get()
        if widget is self.game_list:
            self.select_game()
            if self.index is not None:
                self.play.focus_set() if self.play.instate(('!disabled',)) else self.tabs.focus_set()
        elif isinstance(widget, (ttk.Button, ttk.Checkbutton)) and widget.instate(('!disabled',)):
            widget.invoke()
        elif isinstance(widget, ttk.Combobox):
            choices = widget.cget('values')
            widget.current((widget.current() + 1) % len(choices))
        return 'break'

    def back(self, _event=None):
        self.tabs.select(0)
        self.game_list.focus_set()
        return 'break'

    def navigate(self, value):
        pressed = value & ~self.previous_pad
        self.previous_pad = value
        widget = self.root.focus_get()
        if pressed & 0x0300:
            direction = 1 if pressed & 0x0200 else -1
            self.tabs.select((self.tabs.index('current') + direction) % len(self.tabs.tabs()))
            self.tabs.focus_set()
        elif pressed & 0x2000:
            self.back()
        elif pressed & 0x1000:
            self.accept()
        elif pressed & 0x000f and widget:
            backward = bool(pressed & 0x0005)
            if widget is self.game_list and pressed & 3 and self.games:
                current = self.index if self.index is not None else 0
                index = (current + (-1 if backward else 1)) % len(self.games)
                self.game_list.selection_clear(0, 'end')
                self.game_list.selection_set(index)
                self.game_list.see(index)
                self.select_game()
            elif isinstance(widget, ttk.Combobox) and pressed & 12:
                options = widget.cget('values')
                widget.current((widget.current() + (-1 if backward else 1)) % len(options))
            else:
                adjacent = widget.tk_focusPrev() if backward else widget.tk_focusNext()
                if adjacent:
                    adjacent.focus_set()

    def fail(self, message):
        self.status.set(message)
        self.write_log(message + '\n')

    def events(self):
        while True:
            try:
                kind, *data = self.inbox.get_nowait()
            except queue.Empty:
                break
            if kind == 'add':
                self.reading = False
                self.add_game(*data)
            elif kind == 'add-error':
                self.reading = False
                self.fail(data[0])
                self.buttons()
            elif kind == 'log':
                self.write_log(data[0])
                if data[0].strip() == 'Starting game':
                    self.status.set('Playing game…')
            elif kind == 'pad' and data[0] == self.bridge_generation:
                self.navigate(data[1])
            elif kind == 'done':
                self.process = None
                command, code = data
                self.status.set(('Game ready.' if command == 'prepare' else 'Game closed.') if code == 0
                                else f'Process exited with code {code}. See Activity.')
                self.buttons()
                if code == 0 and command == 'prepare':
                    self.play.focus_set()
        self.root.after(25, self.events)

    def close(self):
        if self.process is not None or self.reading:
            self.status.set('Wait for preparation or close the game before closing the library.')
            return
        self.persist()
        if self.bridge and self.bridge.poll() is None:
            self.bridge.terminate()
        self.root.destroy()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--library', type=Path, default=Path(os.environ.get('LOCALAPPDATA', Path.home())) / 'PeanutsNative/library.json')
    parser.add_argument('--host', type=Path)
    parser.add_argument('--importer', type=Path)
    args = parser.parse_args()
    if os.name != 'nt':
        parser.exit(1, 'The Windows launcher runs on Windows.\n')
    root = tk.Tk()
    try:
        Launcher(root, args.library, args.host, args.importer)
    except (ValueError, OSError) as error:
        messagebox.showerror('Peanuts Native', str(error), parent=root)
        root.destroy()
        return 1
    root.mainloop()
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
