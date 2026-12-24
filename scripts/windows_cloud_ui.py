"""Tk controls and background jobs for Windows cloud saves."""
from pathlib import Path
import threading
import tkinter as tk
from tkinter import messagebox, ttk

import windows_cloud as cloud
import windows_library as library
from windows_webdav import WebDAV, protect, SyncError, Conflict, CompatibilityRequired


class CloudPanel:
    def __init__(self, app):
        self.app = app
        self.frame = ttk.Frame(app.tabs, padding=10)
        app.tabs.add(self.frame, text='Cloud saves')
        cfg = app.state.get('cloud', {})
        self.directory = str(app.state_file.absolute().parent / 'cloud-state')
        self.per_game = tk.BooleanVar(value=True)
        self.status = tk.StringVar(value='Off by default. Save connection settings before syncing.')
        self.history = []
        self.fields = {}
        top = ttk.Frame(self.frame)
        top.pack(fill='x')
        for key, label, default in [('enabled', 'Enable WebDAV', False), ('before', 'Before play', True),
                                    ('during', 'During play', True), ('after', 'On exit', True)]:
            var = self.fields[key] = tk.BooleanVar(value=cfg.get(key, default))
            ttk.Checkbutton(top, text=label, variable=var,
                            command=self.disable_if_unchecked if key == 'enabled' else None).pack(side='left', padx=4)
        tabs = ttk.Notebook(self.frame)
        tabs.pack(fill='both', expand=True, pady=5)
        setup = ttk.Frame(tabs, padding=6)
        game = ttk.Frame(tabs, padding=6)
        tabs.add(setup, text='Connection')
        tabs.add(game, text='Sync and history')
        self.tabs, self.game = tabs, game
        setup.columnconfigure(1, weight=1)
        setup.columnconfigure(3, weight=1)
        for index, (key, label, default) in enumerate([
                ('url', 'WebDAV URL', ''), ('folder', 'Remote folder', 'PeanutsNative/saves'),
                ('user', 'Username', ''), ('password', 'Password', ''),
                ('profile', 'Save profile', 'default'), ('device', 'Device name', 'Windows'),
                ('interval', 'Interval (s)', '60'), ('keep', 'Versions', '10')]):
            row, col = (index, 0) if index < 2 else (index // 2 + 1, 2 * (index % 2))
            ttk.Label(setup, text=label).grid(row=row, column=col, padx=4, sticky='w')
            var = self.fields[key] = tk.StringVar(value='' if key == 'password' else cfg.get(key, default))
            ttk.Entry(setup, textvariable=var, width=12, show='*' if key == 'password' else '').grid(
                row=row, column=col + 1, columnspan=3 if index < 2 else 1, sticky='ew', pady=2)
        ttk.Label(setup, text='HTTP sends passwords and saves unencrypted. Prefer HTTPS.').grid(
            row=5, column=0, columnspan=4, sticky='w')
        buttons = ttk.Frame(setup)
        buttons.grid(row=6, column=0, columnspan=4, sticky='w', pady=3)
        for text, action in [('Test connection', 'test'), ('Save settings', 'save')]:
            ttk.Button(buttons, text=text, command=lambda a=action: self.run(a)).pack(side='left', padx=3)
        self.fallback = tk.BooleanVar(value=cfg.get('allow_compatibility', False))
        ttk.Checkbutton(buttons, text='Allow fallback', variable=self.fallback,
                        command=self.toggle_fallback).pack(side='left', padx=5)
        for key in self.scope_keys:
            self.fields[key].trace_add('write', lambda *_: self.fallback.set(False))
        line = ttk.Frame(game)
        line.pack(fill='x')
        ttk.Checkbutton(line, text='Allow sync for selected game', variable=self.per_game,
                        command=app.persist).pack(side='left')
        ttk.Button(line, text='Play offline once', command=lambda: app.action('launch', offline=True)).pack(side='right')
        line = ttk.Frame(game)
        line.pack(fill='x', pady=5)
        for text, action in [('Sync now', 'sync'), ('Upload', 'upload'), ('Download', 'download'),
                             ('Sync all', 'all')]:
            ttk.Button(line, text=text, command=lambda a=action: self.run(a)).pack(side='left', padx=2)
        self.combo = ttk.Combobox(game, state='readonly')
        self.combo.pack(fill='x', pady=4)
        line = ttk.Frame(game)
        line.pack(fill='x')
        ttk.Button(line, text='Load history', command=lambda: self.run('history')).pack(side='left')
        ttk.Button(line, text='Restore selected', command=lambda: self.run('restore')).pack(side='left', padx=4)
        ttk.Label(self.frame, textvariable=self.status, wraplength=560).pack(anchor='w')

    scope_keys = ('url', 'user', 'folder', 'profile')

    def toggle_fallback(self):
        if self.fallback.get():
            self.fallback.set(False)
            self.run('test')
        else:
            self.status.set('Save settings to require strict mode again.')

    def offer_fallback(self, cfg, reason):
        if any(self.fields[k].get().strip() != cfg.get(k, '') for k in self.scope_keys):
            self.status.set('Connection settings changed. Test the connection again.')
            return False
        if not messagebox.askyesno('WebDAV compatibility mode',
                f'{reason}\n\nAllow compatibility mode for {cfg["url"]}?\n'
                'Strict mode will still be tried first. Compatibility mode checks before and after '
                'upload, but simultaneous uploads can overwrite the cloud index. '
                'Sync one device at a time. Older snapshots remain on the server.',
                default=messagebox.NO, parent=self.app.root):
            self.status.set('Strict mode retained. No compatibility upload was made.')
            return False
        self.fallback.set(True)
        saved = self.app.state.get('cloud', {})
        if all(saved.get(k) == cfg.get(k) for k in self.scope_keys):
            saved['allow_compatibility'] = True
            self.app.persist()
        self.status.set('Compatibility fallback allowed. Strict mode is still preferred.')
        return True

    def disable_if_unchecked(self):
        if not self.fields['enabled'].get():
            self.app.state.setdefault('cloud', {})['enabled'] = False
            self.app.persist()
            self.status.set('Disabled for subsequent launches.')

    def select(self, game):
        self.per_game.set(game.get('cloud_sync', True))
        self.history = []
        self.combo.set('')
        self.combo.configure(values=())
        self.status.set(game.get('cloud_status', 'No sync recorded for this game.'))

    def config(self):
        cfg = {k: v.get() for k, v in self.fields.items()}
        password = cfg.pop('password')
        for key in ('url', 'folder', 'user', 'device', 'profile'):
            cfg[key] = cfg[key].strip()
        if not cfg['interval'].isdigit() or not 15 <= int(cfg['interval']) <= 3600:
            raise SyncError('Use an interval between 15 and 3600 seconds.')
        if not cfg['keep'].isdigit() or not 2 <= int(cfg['keep']) <= 50:
            raise SyncError('Keep 2 to 50 versions.')
        old = self.app.state.get('cloud', {})
        if self.fallback.get():
            cfg['allow_compatibility'] = True
        if password:
            if not cfg['user']:
                raise SyncError('Enter a username for this password.')
            cfg['secret'] = protect(password)
        elif (old.get('url'), old.get('user')) == (cfg['url'], cfg['user']):
            cfg['secret'] = old.get('secret', '')
        if cfg['enabled'] or cfg['url']:
            WebDAV(cfg)
        return cfg

    def run(self, action):
        app = self.app
        if app.process or app.reading:
            self.status.set('Wait for the current game or job to finish.')
            return
        try:
            cfg = self.config()
            if action == 'save':
                app.state['cloud'] = cfg
                app.persist()
                self.fields['password'].set('')
                self.status.set('WebDAV settings saved.' if cfg['enabled'] else 'Cloud sync disabled.')
                return
            if action == 'test':
                self.background(lambda: WebDAV(cfg).probe(), cfg, action)
                return
            if not cfg['enabled'] or cfg != app.state.get('cloud'):
                raise SyncError('Enable WebDAV and save the connection settings first.')
            app.persist()
            if action != 'all' and (app.index is None or not self.per_game.get()):
                raise SyncError('Select a game and allow sync for it.')
            revision = None
            if action == 'restore':
                if self.combo.current() < 0:
                    raise SyncError('Load history and select a version.')
                revision = self.history[self.combo.current()]['id']
            if action in ('upload', 'download', 'restore'):
                detail = {'upload': 'Publish local progress as the newest version?',
                          'download': 'Back up local progress and replace it with the current cloud version?',
                          'restore': 'Back up local progress and restore this version? Check the game version first.'}
                if not messagebox.askyesno('Cloud saves', detail[action], parent=app.root):
                    return
            source = app.games if action == 'all' else [app.games[app.index]]
            games = [dict(g, cloud=cfg, cloud_state=self.directory, save_root=app.state['save_root'])
                     for g in source if g.get('cloud_sync', True)]
            host = Path(app.host.get()).resolve()
            if not games:
                raise SyncError('No games enabled for sync.')
        except Exception as error:
            self.status.set(cloud.safe_error(error))
            return

        def job():
            failures = 0
            for g in games:
                try:
                    work = Path(g['work']) if g['work'] else library.default_work(Path(g['source']), g['id'])
                    if not library.prepared(g, work):
                        raise SyncError('Prepare this game before syncing.')
                    _, env = library.launch_spec(g, work, host)
                    session = library.cloud_session(g, env)
                    if action == 'history':
                        return session.head()[0]
                    try:
                        result = session.sync('sync' if action == 'all' else action, revision)
                    except Conflict as error:
                        if action == 'sync' and hasattr(error, 'expected'):
                            return session, str(error), error.expected
                        raise
                except CompatibilityRequired:
                    raise
                except Exception as error:
                    if action != 'all':
                        raise
                    failures += 1
                    result = cloud.safe_error(error)
                app.inbox.put(('cloud-result', g['work'], g['id'], result))
            return f'{len(games)} games checked. {failures} need attention. See Activity.' if action == 'all' else result

        self.background(job, cfg, action)

    def background(self, job, cfg, action):
        app = self.app
        app.reading = True
        app.game_list.configure(state='disabled')
        app.buttons()
        self.status.set('Contacting WebDAV…')
        def worker():
            try:
                result = job()
            except CompatibilityRequired as error:
                result = error
            except Exception as error:
                result = cloud.safe_error(error)
            app.inbox.put(('cloud', result, cfg, action))
        threading.Thread(target=worker, daemon=True).start()

    def finish(self, result, cfg, action):
        app = self.app
        app.reading = False
        app.game_list.configure(state='normal')
        app.buttons()
        if isinstance(result, CompatibilityRequired):
            if self.offer_fallback(cfg, str(result)):
                self.run(action)
            return
        if isinstance(result, tuple):
            session, detail, expected = result
            answer = messagebox.askyesnocancel('Save conflict', detail +
                '\n\nYes — keep local and upload\nNo — use WebDAV and back up local\nCancel — keep both unchanged',
                parent=app.root)
            if answer is not None:
                self.background(lambda: session.sync('upload' if answer else 'download', expected=expected),
                                cfg, 'sync')
                return
            result = 'Conflict unresolved. Both copies retained.'
        elif isinstance(result, list):
            self.history = result
            self.combo.configure(values=[cloud.describe(row) for row in result])
            self.combo.set('')
            if result:
                self.combo.current(0)
            result = f'{len(result)} cloud versions, newest first.'
        if action == 'test' and self.fallback.get() and not app.state.get('cloud', {}).get('allow_compatibility'):
            result += ' Choose Save settings to remember it.'
        self.status.set(result)
        app.write_log('[cloud] ' + result + '\n')
