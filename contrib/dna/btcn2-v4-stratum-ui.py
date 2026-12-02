#!/usr/bin/env python3
"""Windows desktop control panel for the experimental BTC Native2 V4.1 bridge."""
import ipaddress
import json
import os
from pathlib import Path
import queue
import re
import subprocess
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, scrolledtext, ttk


ROOT = Path(__file__).resolve().parents[2]
BRIDGE = Path(__file__).with_name('btcn2-v4-stratum-bridge.py')
DEFAULT_CLI = ROOT / 'build-dna-wallet-release' / 'bin' / 'bitcoin-cli.exe'
SETTINGS = Path(os.environ.get('LOCALAPPDATA', Path.home())) / 'BTCNative2' / 'stratum-ui-v4.json'
BG = '#101827'
PANEL = '#17243a'
TEXT = '#edf4ff'
MUTED = '#9cb0cc'
ACCENT = '#f7931a'


def build_command(values, python_executable=sys.executable):
    """Validate the form and return argv/env; never place the secret in argv."""
    cli = Path(values['cli']).expanduser()
    datadir = Path(values['datadir']).expanduser()
    if not cli.is_file():
        raise ValueError('Select the bitcoin-cli.exe file from the current V4 build.')
    if not datadir.is_dir():
        raise ValueError('Select the data directory of the running V4 node.')
    if not values['address'].strip():
        raise ValueError('Enter a BTCN2 test-network reward address.')
    try:
        ipaddress.ip_address(values['listen'])
    except ValueError as exc:
        raise ValueError('The listen IP must belong to the computer running the bridge.') from exc
    for name, label, minimum, maximum in [('rpc_port', 'RPC port', 1, 65535),
                                           ('port', 'Stratum port', 1, 65535),
                                           ('rx_tries', 'RandomX per round', 1, 100000)]:
        try:
            value = int(values[name])
        except ValueError as exc:
            raise ValueError(f'{label} must be an integer.') from exc
        if not minimum <= value <= maximum:
            raise ValueError(f'{label} must be between {minimum} and {maximum}.')
    try:
        share_difficulty = float(values['share_difficulty'])
    except ValueError as exc:
        raise ValueError('Share difficulty must be positive.') from exc
    if not 0 < share_difficulty < float('inf'):
        raise ValueError('Share difficulty must be a finite positive number.')
    if values['listen'] not in ('127.0.0.1', '::1') and not values['password']:
        raise ValueError('Set a password when exposing Stratum on a LAN address.')
    argv = [python_executable, '-u', str(BRIDGE), '--cli', str(cli.resolve()),
            '--datadir', str(datadir.resolve()), '--rpc-port', str(int(values['rpc_port'])),
            '--address', values['address'].strip(), '--listen', values['listen'],
            '--port', str(int(values['port'])), '--rx-tries', str(int(values['rx_tries'])),
            '--share-difficulty', str(share_difficulty)]
    env = os.environ.copy()
    env['BTCN2_STRATUM_PASSWORD'] = values['password']
    return argv, env


class StratumUI(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title('BTC Native2 V4.1 · Stratum')
        self.geometry('940x710')
        self.minsize(760, 580)
        self.configure(bg=BG)
        self.process = None
        self.events = queue.Queue()
        self.jobs = 0
        self.blocks = 0
        self.settings = self.load_settings()
        self.vars = {}
        self.style_widgets()
        self.make_widgets()
        self.after(150, self.poll)
        self.protocol('WM_DELETE_WINDOW', self.close)

    @staticmethod
    def load_settings():
        try:
            return json.loads(SETTINGS.read_text(encoding='utf-8'))
        except (OSError, ValueError):
            return {}

    def save_settings(self):
        # The Stratum password is intentionally never written to disk.
        data = {key: variable.get() for key, variable in self.vars.items() if key != 'password'}
        SETTINGS.parent.mkdir(parents=True, exist_ok=True)
        SETTINGS.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding='utf-8')

    def style_widgets(self):
        style = ttk.Style(self)
        style.theme_use('clam')
        style.configure('Panel.TFrame', background=PANEL)
        style.configure('App.TFrame', background=BG)
        style.configure('App.TLabel', background=BG, foreground=TEXT, font=('Segoe UI', 10))
        style.configure('Muted.TLabel', background=BG, foreground=MUTED, font=('Segoe UI', 9))
        style.configure('Panel.TLabel', background=PANEL, foreground=TEXT, font=('Segoe UI', 10))
        style.configure('Panel.TEntry', fieldbackground='#223450', foreground=TEXT,
                        insertcolor=TEXT, bordercolor='#354c6b', padding=5)
        style.configure('App.TButton', font=('Segoe UI', 10), padding=(12, 7))

    def make_widgets(self):
        shell = ttk.Frame(self, style='App.TFrame', padding=20)
        shell.pack(fill='both', expand=True)
        tk.Label(shell, text='BTC Native2 V4.1  /  STRATUM', bg=BG, fg=TEXT,
                 font=('Segoe UI Semibold', 20)).pack(anchor='w')
        ttk.Label(shell, text='Experimental bridge · V4 node creates RandomX tickets, S19j performs SHA-256',
                  style='Muted.TLabel').pack(anchor='w', pady=(2, 15))

        form = ttk.Frame(shell, style='Panel.TFrame', padding=16)
        form.pack(fill='x')
        form.columnconfigure(1, weight=1)
        form.columnconfigure(3, weight=1)
        defaults = {'cli': str(DEFAULT_CLI), 'datadir': '', 'address': '', 'rpc_port': '30551',
                    'listen': '127.0.0.1', 'port': '3333', 'rx_tries': '100',
                    'share_difficulty': '1', 'password': ''}
        for key, value in defaults.items():
            self.vars[key] = tk.StringVar(value=self.settings.get(key, value) if key != 'password' else '')

        self.field(form, 0, 0, 'bitcoin-cli V4', 'cli', browse='file')
        self.field(form, 1, 0, 'Node data directory', 'datadir', browse='dir')
        self.field(form, 2, 0, 'Reward address', 'address')
        self.field(form, 3, 0, 'Listen IP', 'listen')
        self.field(form, 3, 2, 'Stratum port', 'port')
        self.field(form, 4, 0, 'Node RPC port', 'rpc_port')
        self.field(form, 4, 2, 'RandomX per round', 'rx_tries')
        self.field(form, 5, 0, 'Share difficulty', 'share_difficulty')
        self.field(form, 5, 2, 'ASIC password', 'password', secret=True)

        status = ttk.Frame(shell, style='App.TFrame')
        status.pack(fill='x', pady=(16, 8))
        self.status = tk.StringVar(value='Stopped')
        self.job_text = tk.StringVar(value='Job: 0')
        self.block_text = tk.StringVar(value='Block: 0')
        tk.Label(status, textvariable=self.status, bg=BG, fg=ACCENT,
                 font=('Segoe UI Semibold', 11)).pack(side='left')
        ttk.Label(status, textvariable=self.job_text, style='App.TLabel').pack(side='left', padx=22)
        ttk.Label(status, textvariable=self.block_text, style='App.TLabel').pack(side='left')

        actions = ttk.Frame(shell, style='App.TFrame')
        actions.pack(fill='x', pady=(0, 10))
        self.start_button = ttk.Button(actions, text='Start Stratum', command=self.start, style='App.TButton')
        self.start_button.pack(side='left')
        self.stop_button = ttk.Button(actions, text='Stop', command=self.stop, style='App.TButton')
        self.stop_button.pack(side='left', padx=8)
        self.stop_button.state(['disabled'])
        ttk.Button(actions, text='Copy URL', command=self.copy_url,
                   style='App.TButton').pack(side='left')
        self.pool_url = tk.StringVar()
        ttk.Label(shell, textvariable=self.pool_url, style='Muted.TLabel').pack(anchor='w', pady=(0, 8))
        self.vars['listen'].trace_add('write', lambda *_: self.update_url())
        self.vars['port'].trace_add('write', lambda *_: self.update_url())
        self.update_url()
        ttk.Label(shell, text='LOG', style='App.TLabel').pack(anchor='w', pady=(4, 5))
        self.log = scrolledtext.ScrolledText(shell, height=13, bg='#0b1322', fg=TEXT,
            insertbackground=TEXT, relief='flat', font=('Consolas', 9), wrap='word', state='disabled')
        self.log.pack(fill='both', expand=True)
        ttk.Label(shell, text='Use only on the V4 test network. S19j firmware with an empty extranonce is not validated.',
                  style='Muted.TLabel').pack(anchor='w', pady=(10, 0))

    def field(self, parent, row, column, label, key, browse=None, secret=False):
        offset = column
        ttk.Label(parent, text=label, style='Panel.TLabel').grid(
            row=row, column=offset, sticky='w', padx=(0, 8), pady=7)
        entry = ttk.Entry(parent, textvariable=self.vars[key], style='Panel.TEntry',
                          show='•' if secret else '')
        span = 2 if browse else (3 if key == 'address' else 1)
        entry.grid(row=row, column=offset + 1, columnspan=span,
                   sticky='ew', padx=(0, 8), pady=7)
        if browse:
            def choose():
                value = filedialog.askopenfilename(filetypes=[('bitcoin-cli', 'bitcoin-cli.exe')]) if browse == 'file' else filedialog.askdirectory()
                if value:
                    self.vars[key].set(value)
            ttk.Button(parent, text='…', width=3, command=choose).grid(row=row, column=3, padx=(0, 10))

    def values(self):
        return {key: variable.get().strip() for key, variable in self.vars.items()}

    def update_url(self):
        scope = 'localhost only' if self.vars['listen'].get() in ('127.0.0.1', '::1') else 'LAN'
        self.pool_url.set(f"Pool URL ({scope}): stratum+tcp://{self.vars['listen'].get()}:{self.vars['port'].get()}")

    def copy_url(self):
        self.clipboard_clear()
        self.clipboard_append(f"stratum+tcp://{self.vars['listen'].get()}:{self.vars['port'].get()}")

    def append_log(self, line):
        self.log.configure(state='normal')
        self.log.insert('end', line.rstrip() + '\n')
        self.log.see('end')
        self.log.configure(state='disabled')
        if line.startswith('job='):
            self.jobs += 1
            self.job_text.set(f'Job: {self.jobs}')
            self.status.set('Running')
        if line.startswith('BLOCK '):
            self.blocks += 1
            self.block_text.set(f'Block: {self.blocks}')
        if line.startswith('work error:') or line.startswith('block rejected:'):
            self.status.set('Running · errors detected, see log')

    def start(self):
        if self.process and self.process.poll() is None:
            return
        try:
            argv, env = build_command(self.values())
            self.save_settings()
            creationflags = getattr(subprocess, 'CREATE_NO_WINDOW', 0)
            self.process = subprocess.Popen(argv, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT, text=True, bufsize=1, creationflags=creationflags)
        except (ValueError, OSError) as exc:
            messagebox.showerror('Unable to start Stratum', str(exc), parent=self)
            return
        self.jobs = self.blocks = 0
        self.job_text.set('Job: 0')
        self.block_text.set('Block: 0')
        self.status.set('Starting…')
        self.start_button.state(['disabled'])
        self.stop_button.state(['!disabled'])
        self.append_log(f'Started bridge PID {self.process.pid}.')
        threading.Thread(target=self.read_process, args=(self.process,), daemon=True).start()

    def read_process(self, process):
        try:
            for line in process.stdout:
                self.events.put(('log', line))
        finally:
            self.events.put(('exit', process.wait()))

    def poll(self):
        try:
            while True:
                kind, value = self.events.get_nowait()
                if kind == 'log':
                    self.append_log(value)
                    if 'listening on' in value:
                        self.status.set('Running')
                elif kind == 'exit':
                    self.status.set(f'Stopped (code {value})')
                    self.start_button.state(['!disabled'])
                    self.stop_button.state(['disabled'])
                    self.process = None
        except queue.Empty:
            pass
        self.after(150, self.poll)

    def stop(self):
        process = self.process
        if process and process.poll() is None:
            process.terminate()
            self.append_log('Bridge stop requested.')

    def close(self):
        self.stop()
        self.destroy()


if __name__ == '__main__':
    StratumUI().mainloop()
