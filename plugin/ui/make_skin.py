#!/usr/bin/env python3
"""Write ../skins/TUI.json and Q-Links.json from layout.json and build/params.json, and the round Track Edit picture.

    make_skin.py SDK_FOLDER       (needs Pillow, and a native build first for build/params.json)

What the MPC taught us (Scratchivision and MPC Chess, on the XL and Live III): fixed text must be part of a picture,
because Text labels never draw. Anything drawn over a button kills its taps, so buttons carry their own captions.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'skins')
sys.path.insert(0, os.path.join(sys.argv[1], 'tools'))
L = json.load(open(os.path.join(HERE, 'layout.json')))
T = json.load(open(os.path.join(HERE, '..', '..', 'theme', 'tokens.json')))
INDEX = {p['name']: p['index'] for p in json.load(open(os.path.join(HERE, '..', 'build', 'params.json')))['params']}


def color(name):
    def find(o):
        if isinstance(o, dict):
            if name in o:
                v = o[name]
                return v if isinstance(v, str) else v.get('hex') or v.get('value')
            return next((r for r in map(find, o.values()) if r), None)
        if isinstance(o, list):
            return next((i.get('hex') or i.get('value') for i in o if isinstance(i, dict) and i.get('name', '').lower() == name), None)
    return 'ff' + find(T).lstrip('#').lower()


def entry(name, kind, data, box, show='Show'):
    return {'version': 2, 'componentData': {'version': 1, 'name': name, 'type': kind, 'data': data},
            'handle remapping': {'version': 1, 'map': []},
            'bounds': {'version': 1, 'acceptsHWFocus': 'No', 'showWhenDataModelInvalid': show, 'whenVisible': 'Always',
                       'boundsType': 'Absolute', 'bounds': ' '.join('%g' % v for v in box)}}


def button(pic, param, box, at=1, of=1):
    return entry(pic, 'Button', {'version': 2, 'onImage': pic + '_on.png', 'offImage': pic + '_off.png', 'buttonId': at,
                                 'numButtonsInGroup': of, 'handleName': 'Parameter %d' % INDEX[param],
                                 'gestureBehaviour': 'Instant'}, box, 'Hide')


def value(param, box, size, tint):
    style = {'version': 1, 'font': {'version': 1, 'name': 'Titillium Web', 'style': 'Regular', 'height': float(size)},
             'colour': color(tint), 'justification': 'left verticallyCentred', 'case': 'Original'}
    return entry(param.lower(), 'Label', {'version': 1, 'textStyle': style, 'type': 'Value',
                                          'handleName': 'Parameter %d' % INDEX[param]}, box, 'Hide')


c, n, g = L['cards'], L['notes'], L['cards']['glow']
parts = [value('Status', L['status'][:4], L['status'][4], 'champagne'), value('Last Cut', L['info'][:4], L['info'][4], 'orchid')]
for i in range(len(L['scenes'])):
    parts.append(value('Pad %d' % (i + 1), (n['x'] + i * n['step'], n['y'], n['w'], n['h']), n['size'], 'champagne'))
    parts.append(button('scene%d' % (i + 1), 'Set Pad %d' % (i + 1), (c['x'] + i * c['step'] - g, c['y'] - g, c['w'] + 2 * g, c['h'] + 2 * g)))
for b in L['buttons']:
    parts.append(button(b['id'], b['param'], b['box'], b.get('at', 1), b.get('of', 1)))

back = {'version': 1, 'colour': color('plum'), 'image': 'page.png'}
tab = {'version': 1, 'tabName': 'SCENES', 'fnKeyIndex': 0, 'fnKeySubIndex': 0,
       'componentDefinition': {'version': 2, 'actions': [], 'backgroundData': {'version': 1, 'focussed': back, 'unfocussed': back},
                               'ignoreMousePresses': False, 'disableCoarseDataWheel': False, 'componentsData': parts},
       'qlinkBoundsData': []}
page = {'version': 1, 'componentDefinitions': {'version': 2, 'importFiles': [], 'localComponentDefinitions': []},
        'replacementStrings': [{'key': 'Parameter %d' % INDEX['Video'], 'value': ['Off', 'On']},
                               {'key': 'Parameter %d' % INDEX['Scene Ends'], 'value': ['MPC screen', 'Loop', 'Hold']}],
        'info': {'version': 1, 'type': 'CompleteDescription'}, 'tabs': [tab]}
json.dump({'pageData': page}, open(os.path.join(OUT, 'TUI.json'), 'w'), indent=1)

# Physical knobs 1 and 2 are "Q-Link 13" and "Q-Link 9" in this file (checked on the XL, 2026-11-24).
knobs = {'Q-Link %d' % k: -1 for k in range(1, 17)}
knobs['Q-Link 13'], knobs['Q-Link 9'] = INDEX['Video'], INDEX['Scene Ends']
json.dump({'version': 4, 'info': {'version': 1, 'type': 'CompleteDescription'},
           'Screen Mode Q-Links': {'version': 4, 'map': [{'Tab': 1, 'SubTab': 1, 'Bank Direction': 'RowTopDown', 'Q-Links': knobs}]},
           'Program Mode Q-Links': knobs}, open(os.path.join(OUT, 'Q-Links.json'), 'w'), indent=1)

try:
    from PIL import Image, ImageDraw
    import skin_art
    tile = Image.open(os.path.join(HERE, '..', 'skins', 'scene2_off.png')).convert('RGBA')
    ball = tile.crop((79, 14, 229, 164)).resize((600, 600), Image.LANCZOS)
    ImageDraw.Draw(ball).ellipse((0, 0, 599, 599), outline='#' + color('pink')[2:], width=44)   # stands out on the MPC's grey
    skin_art.track_edit_icon(ball, os.path.join(HERE, '..', 'browser_images', 'trackedit.png'))
except ImportError:
    print('Pillow is missing: the Track Edit picture was not redrawn')
print('skin: %d parts' % len(parts))
