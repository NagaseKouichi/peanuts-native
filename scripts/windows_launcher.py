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
from windows_cloud_ui import CloudPanel

LANGUAGES = ('System default', 'en-US', 'en-GB', 'ja', 'zh-Hans', 'zh-Hant', 'ko', 'fr', 'fr-CA',
             'de', 'it', 'es', 'es-419', 'nl', 'pt', 'pt-BR', 'ru', 'pl', 'th')
DEFAULT_HOST = Path(tempfile.gettempdir()) / 'banana-native-arm64' / 'PeanutsNative-D3D12-Preview.exe'
FIELDS = (
    ('work', 'Game data folder', 'folder'),
    ('dlc', 'Additional DLC folder', 'folder'),
    ('fonts', 'Shared fonts folder', 'folder'),
    ('shaders', 'Shader folder (optional)', 'folder'),
    ('shader_info', 'Shader metadata library', 'file'),
    ('save_override', 'Save folder (override)', 'folder'),
)
CONSOLE_FIELDS = (
    ('keys', 'Console keys file', (('Keys file', '*.keys'), ('All files', '*.*'))),
    ('firmware', 'Switch firmware ZIP', (('Firmware ZIP', '*.zip'),)),
    ('importer', 'Peanuts importer', (('Executable', '*.exe'),)),
)


def activate_host_window(line):
    """Hand the launcher's foreground position to the requesting native window."""
    import ctypes
    fields = line.split()
    if len(fields) != 4 or not all(s.isdecimal() and len(s) <= 20 for s in fields[2:]):
        return
    pid, handle = map(int, fields[2:])
    user = ctypes.windll.user32
    user.GetForegroundWindow.restype = ctypes.c_void_p
    foreground = ctypes.c_void_p(user.GetForegroundWindow())
    owner = ctypes.c_ulong()
    if not user.GetWindowThreadProcessId(foreground, ctypes.byref(owner)) or owner.value != os.getpid():
        return
    window = ctypes.c_void_p(handle)
    if not user.GetWindowThreadProcessId(window, ctypes.byref(owner)) or owner.value != pid:
        return
    name = ctypes.create_unicode_buffer(64)
    user.GetClassNameW(window, name, len(name))
    if name.value in ('PeanutsNativeGame', 'PeanutsPipelineProgress') and user.IsWindowVisible(window):
        user.SetForegroundWindow(window)


class Launcher:
    PIPELINE_MODES = {'full': 'Full', 'history': 'History only', 'background': 'Background', 'off': 'Off'}
    WINDOWED = 'Windowed'
    BORDERLESS = 'Borderless fullscreen'
    SPATIAL_UPSCALER = 'FSR 1'
    SGSR_UPSCALER = 'Snapdragon GSR 1 (SGSR)'
    HEXAGON_UPSCALER = 'Hexagon NPU (HVX, experimental)'
    TEMPORAL_UPSCALER = 'FSR 3.1'
    SGSR2_UPSCALER = 'SGSR 2 (experimental)'
    UPSCALE_OFF = 'Off'
    UPSCALE_QUALITY = 'Quality'
    UPSCALE_BALANCED = 'Balanced'
    UPSCALE_PERFORMANCE = 'Performance'

    def __init__(self, root, state_file, host, importer=None):
        self.root, self.state_file = root, state_file
        self.state = json.loads(state_file.read_text(encoding='utf-8')) if state_file.is_file() else {'games': []}
        self.host = tk.StringVar(value=str(host or self.state.get('host') or DEFAULT_HOST))
        self.games = self.state['games']
        self.default_saves = state_file.absolute().parent / 'saves'
        self.save_root = tk.StringVar(value=self.state.get('save_root') or str(self.default_saves))
        self.index = None
        self.bridge = None
        self.bridge_generation = 0
        self.previous_pad = 0
        self.fsr3_device = None
        self.sgsr2_device = None
        self.fsr3_modes = set()
        self.sgsr2_modes = set()
        self.resolution_modes = {}
        self.fsr3_scene = True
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
        self.display_mode = tk.StringVar(value=self.WINDOWED)
        self.lsfg_dll = tk.StringVar(value=self.state.get('lsfg_dll', ''))
        self.frame_generation = tk.StringVar(value='Off')
        self.lsfg_mult = tk.StringVar(value='2x')
        self.lsfg_flow = tk.StringVar(value='Auto')
        self.lsfg_target = tk.StringVar(value='Auto')
        self.lsfg_dynamic = tk.BooleanVar(value=True)
        self.show_fps = tk.BooleanVar(value=False)
        self.pipeline_mode = tk.StringVar(value=self.PIPELINE_MODES['full'])
        self.dynamic_resolution = tk.BooleanVar(value=True)
        self.resolution = tk.StringVar(value='1080p')
        self.upscaler = tk.StringVar(value=self.UPSCALE_OFF)
        self.upscale_quality = tk.StringVar(value=self.UPSCALE_QUALITY)
        self.upscale_sharpening = tk.BooleanVar(value=True)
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
        display = ttk.Frame(self.tabs, padding=13)
        self.activity_tab = output = ttk.Frame(self.tabs, padding=13)
        self.tabs.add(game, text='Game')
        self.tabs.add(preferences, text='Settings')
        self.tabs.add(display, text='Display')
        fg = ttk.Frame(self.tabs, padding=13)
        self.tabs.add(fg, text='Frame generation')
        fg.columnconfigure(1, weight=1)
        self.choice(fg, 0, 'Frame generation', self.frame_generation, ('Off', 'LSFG', 'Hexagon HVX (experimental)'))
        self.path_row(fg, 1, 'Lossless.dll', self.lsfg_dll, 'file', filetypes=(('Lossless Scaling', '*.dll'),))
        self.choice(fg, 2, 'Maximum multiplier', self.lsfg_mult, ('2x', '3x', '4x'))
        flow_box = self.choice(fg, 3, 'LSFG flow resolution', self.lsfg_flow, ('Auto', '25%', '50%', '75%', '100%'))
        self.choice(fg, 4, 'Output target (FPS)', self.lsfg_target, ('Auto', '60', '90', '120'))
        ttk.Checkbutton(fg, text='Dynamic frame generation', variable=self.lsfg_dynamic).grid(
            row=5, column=0, columnspan=3, sticky='w', pady=5)
        hint = tk.StringVar()
        def update_generation(*_):
            hvx = self.frame_generation.get() == 'Hexagon HVX (experimental)'
            flow_box.configure(state='disabled' if hvx else 'readonly')
            hint.set('HVX uses 256 x 144 flow and adds one frame of delay. No DLL required. '
                     'Choose a GPU upscaler or turn off upscaling.' if hvx else
                     'Auto targets the display refresh rate. Generated frames can increase input latency.')
        self.frame_generation.trace_add('write', update_generation)
        update_generation()
        ttk.Label(fg, textvariable=hint, wraplength=420).grid(row=6, column=0, columnspan=3, sticky='w')
        self.cloud = CloudPanel(self)
        self.tabs.add(output, text='Activity')
        game.columnconfigure(1, weight=1)
        preferences.columnconfigure(1, weight=1)
        display.columnconfigure(1, weight=1)
        self.choice(display, 0, 'Window mode', self.display_mode, (self.WINDOWED, self.BORDERLESS))
        ttk.Checkbutton(display, text='Show FPS', variable=self.show_fps).grid(
            row=1, column=0, columnspan=3, sticky='w', pady=5)
        self.dynamic_box = ttk.Checkbutton(display, text='Dynamic resolution', variable=self.dynamic_resolution)
        self.dynamic_box.grid(row=2, column=0, columnspan=3, sticky='w', pady=5)
        self.resolution_box = self.choice(display, 3, 'Render resolution', self.resolution, ())
        self.fixed_row = display.grid_slaves(row=3)
        self.upscaler_box = self.choice(display, 4, 'Upscaler', self.upscaler,
                                       (self.UPSCALE_OFF, self.SPATIAL_UPSCALER, self.SGSR_UPSCALER))
        self.upscale_quality_box = self.choice(display, 5, 'Upscaling preset', self.upscale_quality,
                                               (self.UPSCALE_QUALITY, self.UPSCALE_BALANCED, self.UPSCALE_PERFORMANCE))
        self.upscale_resolution_row = display.grid_slaves(row=5)
        self.upscale_sharpening_box = ttk.Checkbutton(display, text='Sharpen upscaled image',
                                                      variable=self.upscale_sharpening)
        self.upscale_sharpening_box.grid(row=6, column=0, columnspan=3, sticky='w', pady=5)
        self.native_hint = ttk.Label(display, text='Temporal upscaling requires a lower scene resolution. Select 720p or enable dynamic resolution.',
                                     wraplength=430)
        self.native_hint.grid(row=7, column=0, columnspan=3, sticky='w', pady=5)
        self.choice(display, 8, 'Pipeline warmup', self.pipeline_mode, tuple(self.PIPELINE_MODES.values()))
        self.dynamic_resolution.trace_add('write', self.update_upscalers)
        self.resolution.trace_add('write', self.update_upscalers)
        self.upscaler.trace_add('write', self.update_upscale_controls)
        self.version.trace_add('write', self.update_upscalers)
        self.mode.trace_add('write', self.update_upscalers)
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
        self.path_row(preferences, 5, 'Global saves folder', self.save_root, 'folder')
        ttk.Button(preferences, text='Use default folder', command=lambda: self.save_root.set(
            str(self.default_saves))).grid(row=6, column=1, sticky='w', pady=5)
        ttk.Label(preferences, text='Each game uses its application ID here unless a game folder is set. '
                  'Existing saves are copied on next launch. Originals are kept.',
                  wraplength=460).grid(row=7, column=0, columnspan=3, sticky='w', pady=5)
        ttk.Label(preferences, text='Direction pad to navigate, A to select, B to return, L / R to switch tabs.',
                  wraplength=360).grid(row=8, column=0, columnspan=3, sticky='w', pady=8)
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
        ttk.Label(frame, text=label).grid(row=row, column=0, sticky='w', padx=(0, 12), pady=2)
        entry = ttk.Entry(frame, textvariable=variable)
        entry.grid(row=row, column=1, sticky='ew', pady=2)

        def browse():
            pick = filedialog.askdirectory if kind == 'folder' else filedialog.askopenfilename
            options = {'filetypes': filetypes} if filetypes else {}
            selected = pick(parent=self.root, title=label, **options)
            if selected:
                variable.set(selected)
                if changed:
                    changed()

        ttk.Button(frame, text='Browse', command=browse, padding=(13, 3)).grid(row=row, column=2, padx=(8, 0))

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
        if self.reading:
            return
        selection = self.game_list.curselection()
        if selection and selection[0] != self.index:
            self.capture()
            self.show_game(selection[0])

    def show_game(self, index):
        self.index = index
        game = self.games[index] if index is not None else {}
        self.cloud.select(game)
        self.title.set(game.get('name', 'Game library'))
        self.source.set(game.get('source', ''))
        for key, var in self.fields.items():
            var.set(game.get(key, ''))
        self.version_box.configure(values=tuple(str(v) for v in game.get('versions', [0])))
        self.realtime_versions = library.realtime_versions(game.get('id'))
        self.fsr3_modes = library.fsr3_display_modes(game.get('id'), scene=self.fsr3_scene)
        self.sgsr2_modes = library.sgsr2_display_modes(game.get('id'))
        self.resolution_modes = library.resolution_modes(game.get('id'))
        self.realtime.set(bool(game.get('realtime')))
        self.version.set(str(game.get('version', 0)))
        self.language.set(game.get('language') or LANGUAGES[0])
        self.mode.set(game.get('mode', 'handheld'))
        self.display_mode.set(self.BORDERLESS if game.get('display_mode') == 'borderless' else self.WINDOWED)
        self.show_fps.set(game.get('show_fps') is True)
        self.pipeline_mode.set(self.PIPELINE_MODES.get(game.get('pipeline_mode'), self.PIPELINE_MODES['full']))
        # Older docked profiles used native output unless temporal scaling was selected.
        native = any('native' in choices.values() for choices in self.resolution_modes.values())
        self.dynamic_resolution.set(game.get('dynamic_resolution', not native or game.get('upscaler') in ('fsr3', 'sgsr2')))
        self.resolution.set(game.get('resolution', '720p' if self.dynamic_resolution.get() else '1080p'))
        self.upscaler.set({'fsr1': self.SPATIAL_UPSCALER, 'fsr3': self.TEMPORAL_UPSCALER,
                            'sgsr2': self.SGSR2_UPSCALER, 'sgsr': self.SGSR_UPSCALER, 'hexagon': self.HEXAGON_UPSCALER}.get(game.get('upscaler'), self.UPSCALE_OFF))
        self.upscale_quality.set({'performance': self.UPSCALE_PERFORMANCE, 'balanced': self.UPSCALE_BALANCED}
                                 .get(game.get('upscale_quality') if game.get('upscaler') in ('fsr3', 'sgsr2') else None,
                                      self.UPSCALE_QUALITY))
        self.frame_generation.set(game.get('frame_generation', 'Off'))
        self.lsfg_mult.set(str(game.get('lsfg_mult', 2)) + 'x')
        flow = game.get('lsfg_flow', 0)
        self.lsfg_flow.set(f'{flow}%' if flow else 'Auto')
        self.lsfg_target.set(str(game.get('lsfg_target') or 'Auto'))
        self.lsfg_dynamic.set(game.get('lsfg_dynamic', True))
        self.upscale_sharpening.set(library.upscale_sharpening(game))
        self.update_upscalers()
        self.update_upscale_controls()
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

    def update_upscalers(self, *_):
        key = (f'v{self.version.get()}', self.mode.get())
        choices = self.resolution_modes.get(key, {})
        self.dynamic_box.grid() if choices else self.dynamic_box.grid_remove()
        fixed = choices and not self.dynamic_resolution.get()
        self.resolution_box.configure(values=tuple(choices))
        if choices and self.resolution.get() not in choices:
            self.resolution.set(next(iter(choices)))
        for widget in self.fixed_row:
            widget.grid() if fixed else widget.grid_remove()
        native = fixed and choices.get(self.resolution.get()) == 'native'
        candidate = key in self.fsr3_modes and not native
        if native and key in self.fsr3_modes and self.fsr3_device:
            self.native_hint.grid()
        else:
            self.native_hint.grid_remove()
        values = [self.UPSCALE_OFF, self.SPATIAL_UPSCALER, self.SGSR_UPSCALER]
        if library.hexagon_available(self.host.get()):
            values.append(self.HEXAGON_UPSCALER)
        elif self.upscaler.get() == self.HEXAGON_UPSCALER:
            self.upscaler.set(self.UPSCALE_OFF)
        if candidate and self.fsr3_device:
            values.append(self.TEMPORAL_UPSCALER)
        elif self.upscaler.get() == self.TEMPORAL_UPSCALER and (not candidate or self.fsr3_device is False):
            self.upscaler.set(self.UPSCALE_OFF if native else self.SPATIAL_UPSCALER)
        sg_candidate = key in self.sgsr2_modes and not native
        if sg_candidate and self.sgsr2_device:
            values.append(self.SGSR2_UPSCALER)
        elif self.upscaler.get() == self.SGSR2_UPSCALER and (not sg_candidate or self.sgsr2_device is False):
            self.upscaler.set(self.UPSCALE_OFF if native else self.SPATIAL_UPSCALER)
        self.upscaler_box.configure(values=values)
        self.update_upscale_controls()

    def update_upscale_controls(self, *_):
        mode = self.upscaler.get()
        for widget in self.upscale_resolution_row:
            if mode in (self.TEMPORAL_UPSCALER, self.SGSR2_UPSCALER) and (self.dynamic_resolution.get() or
                    (f'v{self.version.get()}', self.mode.get()) not in self.resolution_modes):
                widget.grid()
            else:
                widget.grid_remove()
        self.upscale_sharpening_box.state(['disabled' if mode == self.UPSCALE_OFF else '!disabled'])

    def capture(self):
        if self.index is None:
            return
        game = self.games[self.index]
        game['cloud_sync'] = self.cloud.per_game.get()
        if self.resolution_modes:
            game.update(dynamic_resolution=self.dynamic_resolution.get(), resolution=self.resolution.get())
        game.update({key: var.get().strip() for key, var in self.fields.items()})
        game.update(version=int(self.version.get()), mode=self.mode.get(), realtime=self.realtime.get(),
                    display_mode='borderless' if self.display_mode.get() == self.BORDERLESS else 'windowed',
                    show_fps=self.show_fps.get(),
                    pipeline_mode=next(k for k, v in self.PIPELINE_MODES.items() if v == self.pipeline_mode.get()),
                    upscaler={self.SPATIAL_UPSCALER: 'fsr1', self.TEMPORAL_UPSCALER: 'fsr3',
                              self.SGSR2_UPSCALER: 'sgsr2', self.SGSR_UPSCALER: 'sgsr', self.HEXAGON_UPSCALER: 'hexagon'}.get(self.upscaler.get(), 'off'),
                    upscale_quality=self.upscale_quality.get().lower(),
                    frame_generation=self.frame_generation.get(),
                    lsfg_mult=int(self.lsfg_mult.get().rstrip('x')),
                    lsfg_flow=int(self.lsfg_flow.get().rstrip('%').replace('Auto', '0')),
                    lsfg_target=int(self.lsfg_target.get().replace('Auto', '0')),
                    lsfg_dynamic=self.lsfg_dynamic.get(),
                    upscale_sharpening=self.upscale_sharpening.get(),
                    language='' if self.language.get() == LANGUAGES[0] else self.language.get())

    def persist(self):
        self.capture()
        self.state['lsfg_dll'] = self.lsfg_dll.get().strip()
        self.state['host'] = self.host.get().strip()
        self.state['save_root'] = self.save_root.get().strip() or str(self.default_saves)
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

    def action(self, command, offline=False):
        if self.index is None or self.process is not None or self.reading:
            return
        self.capture()
        game = dict(self.games[self.index], lsfg_dll=self.lsfg_dll.get().strip(),
                    save_root=self.save_root.get().strip() or str(self.default_saves))
        work = Path(game['work']) if game['work'] else library.default_work(Path(game['source']), game['id'])
        host = Path(self.host.get()).resolve()
        try:
            self.persist()
            if command == 'launch' and not offline:
                game.update(cloud=self.state.get('cloud', {}), cloud_state=self.cloud.directory)
            self.running_game = self.games[self.index]
            self.cloud_request = game.get('cloud', {}).copy()
            self.cloud_capability_error = None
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
        self.tabs.select(self.activity_tab)

        def read(process):
            try:
                with process.stdin:
                    process.stdin.write(request)
            except BrokenPipeError:
                pass
            # Buffered timing output can follow a fatal stderr message and
            # push it out of the visible Activity area on process exit.
            last_error = ''
            line = ''
            for line in process.stdout:
                if '[RED]' in line:
                    last_error = line[line.index('[RED]'):].rstrip()
                self.inbox.put(('log', line))
            process.stdout.close()
            code = process.wait()
            if code and last_error and last_error not in line:
                self.inbox.put(('log', '\n' + last_error + '\n'))
            self.inbox.put(('done', command, code))

        threading.Thread(target=read, args=(self.process,), daemon=True).start()

    def start_bridge(self):
        if self.bridge and self.bridge.poll() is None:
            self.bridge.terminate()
        self.bridge_generation += 1
        self.previous_pad = 0
        self.fsr3_device = None
        self.sgsr2_device = None
        self.update_upscalers()
        host = Path(self.host.get()).resolve()
        if not host.is_file():
            return

        def probe(generation):
            self.inbox.put(('fsr3', generation, library.temporal_capabilities(host)))

        threading.Thread(target=probe, args=(self.bridge_generation,), daemon=True).start()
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
        # A frame trace can produce thousands of lines per second. Scroll
        # once per batch and let Tk handle input even while the queue grows.
        lines = []
        delay = 1
        for _ in range(512):
            try:
                kind, *data = self.inbox.get_nowait()
            except queue.Empty:
                delay = 25
                break
            if kind == 'log':
                if data[0].startswith('[cloud-compat] '):
                    self.cloud_capability_error = data[0].partition('] ')[2].strip()
                    continue
                if data[0].startswith('[cloud] '):
                    message = data[0][8:].strip()
                    self.cloud.status.set(message)
                    if getattr(self, 'running_game', None) is not None:
                        self.running_game['cloud_status'] = message
                if data[0].startswith('[window] activate '):
                    activate_host_window(data[0])
                    continue
                lines.append(data[0])
                if data[0].strip() == 'Starting game':
                    self.status.set('Playing game…')
                continue
            if lines:
                self.write_log(''.join(lines))
                lines.clear()
            if kind == 'cloud-result':
                work, title, result = data
                for game in self.games:
                    if game['id'] == title and game['work'] == work:
                        game['cloud_status'] = result
                        self.write_log(f"[cloud] {game['name']}: {result}\n")
                        break
            elif kind == 'cloud':
                self.cloud.finish(*data)
            elif kind == 'add':
                self.reading = False
                self.add_game(*data)
            elif kind == 'add-error':
                self.reading = False
                self.fail(data[0])
                self.buttons()
            elif kind == 'pad' and data[0] == self.bridge_generation:
                self.navigate(data[1])
            elif kind == 'fsr3' and data[0] == self.bridge_generation:
                self.fsr3_device, self.fsr3_scene, self.sgsr2_device = data[1]
                title = self.games[self.index].get('id') if self.index is not None else None
                self.fsr3_modes = library.fsr3_display_modes(title, scene=self.fsr3_scene)
                self.update_upscalers()
            elif kind == 'done':
                self.process = None
                command, code = data
                if command == 'launch' and code == 73:
                    self.tabs.select(self.cloud.frame)
                    self.cloud.tabs.select(self.cloud.game)
                    self.cloud.status.set('Sync needs attention. Choose Sync now to resolve, or Play offline once.')
                self.status.set(('Game ready.' if command == 'prepare' else 'Game closed.') if code == 0
                                else f'Process exited with code {code}. See Activity.')
                self.buttons()
                if command == 'launch' and self.cloud_capability_error and self.cloud_request:
                    self.tabs.select(self.cloud.frame)
                    if self.cloud.offer_fallback(self.cloud_request, self.cloud_capability_error):
                        if code == 73 and self.index is not None and self.games[self.index] is self.running_game:
                            self.action('launch')
                        else:
                            self.cloud.status.set('Fallback allowed. Use Sync now to retry the pending save.')
                if code == 0 and command == 'prepare':
                    self.play.focus_set()
        if lines:
            self.write_log(''.join(lines))
        self.root.after(delay, self.events)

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
