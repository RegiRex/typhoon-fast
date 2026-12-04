#!/usr/bin/env python3
# Pandora's Tower: a window to choose the settings, then play (run.sh with the matching options).
# The choices are kept in $WORK/build/launcher.json. --check builds the window and leaves.
import json, os, subprocess, sys
import gi
gi.require_version('Gtk', '4.0')
from gi.repository import Gtk

HERE = os.path.dirname(os.path.realpath(__file__))
DEF = os.path.join(HERE, '..', '..', 'pandora-tower') if os.path.isdir(os.path.join(HERE, '..', 'scripts')) else os.path.join(HERE, '..')
WORK = os.path.realpath(os.environ.get('WORK', DEF))
KEPT = os.path.join(WORK, 'build', 'launcher.json')

RATES = [('60, as on the Wii', 0), ('90', 90), ('120', 120), ('144', 144), ('165', 165), ('240', 240)]
SCALES = [('Automatic, from the screen', 0), ('2x (960 lines)', 2), ('3x (1440 lines)', 3), ('4x (1920 lines)', 4), ('5x (2400 lines)', 5)]
DEFAULTS = {'rate': 0, 'scale': 0, 'smooth': False, 'fullscreen': True, 'prepare': False}

def load():
    s = dict(DEFAULTS)
    try:
        s.update({k: v for k, v in json.load(open(KEPT)).items() if k in DEFAULTS})
    except (OSError, ValueError):
        pass
    return s

def options(s):
    o = []
    if s['rate']: o += ['--fps', str(s['rate'])]
    if s['scale']: o += ['--scale', str(s['scale'])]
    if s['smooth'] and not s['rate']: o += ['--smooth']
    if s['fullscreen']: o += ['--fullscreen']
    if s['prepare']: o += ['--prepare-shaders']
    return o

def build(app):
    s = load()
    win = Gtk.ApplicationWindow(application=app, title="Pandora's Tower")
    win.set_default_size(460, -1)
    box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10, margin_top=18, margin_bottom=18, margin_start=18, margin_end=18)
    win.set_child(box)
    grid = Gtk.Grid(row_spacing=10, column_spacing=14)
    box.append(grid)

    def row(n, label, widget, note=None):
        l = Gtk.Label(label=label, xalign=0)
        grid.attach(l, 0, n, 1, 1)
        widget.set_hexpand(True)
        grid.attach(widget, 1, n, 1, 1)
        if note:
            t = Gtk.Label(label=note, xalign=0, wrap=True)
            t.add_css_class('dim-label')
            grid.attach(t, 1, n + 1, 1, 1)

    def choice(pairs, value):
        d = Gtk.DropDown.new_from_strings([p[0] for p in pairs])
        d.set_selected(next((i for i, p in enumerate(pairs) if p[1] == value), 0))
        return d

    rate = choice(RATES, s['rate'])
    row(0, 'Unlock Frame Cap', rate, 'Real game frames a second. Scenes with speech stay at 60. Some timers and effects may still run fast above 60.')
    scale = choice(SCALES, s['scale'])
    row(2, 'Resolution', scale, 'The Wii drew 480 lines. Automatic picks enough for the screen.')
    smooth = Gtk.Switch(active=s['smooth'], halign=Gtk.Align.START)
    row(4, 'Frame generation', smooth, 'Draws pictures in between at 60 frames a second, for a slower computer. Off when the frame cap is unlocked.')
    full = Gtk.Switch(active=s['fullscreen'], halign=Gtk.Align.START)
    row(6, 'Full screen', full, 'F11 switches while playing.')
    prep = Gtk.Switch(active=s['prepare'], halign=Gtk.Align.START)
    row(8, 'Prepare every shader first', prep, 'A longer start, fewer pauses while playing.')

    def sync(*_):
        smooth.set_sensitive(RATES[rate.get_selected()][1] == 0)
    rate.connect('notify::selected', sync)
    sync()

    def play(_):
        s = {'rate': RATES[rate.get_selected()][1], 'scale': SCALES[scale.get_selected()][1], 'smooth': smooth.get_active(),
             'fullscreen': full.get_active(), 'prepare': prep.get_active()}
        try:
            json.dump(s, open(KEPT, 'w'), indent=1)
        except OSError:
            pass
        subprocess.Popen([os.path.join(HERE, 'run.sh')] + options(s), start_new_session=True)
        win.close()

    b = Gtk.Button(label='Play', margin_top=8)
    b.add_css_class('suggested-action')
    b.connect('clicked', play)
    box.append(b)
    win.set_default_widget(b)
    if '--check' in sys.argv:
        print('launcher: ok,', ' '.join(options(s)) or 'no options')
        app.quit()
        return
    win.present()

if __name__ == '__main__':
    app = Gtk.Application(application_id='io.github.regirex.pandora-launcher')
    app.connect('activate', build)
    app.run([])
