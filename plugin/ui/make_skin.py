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


def P(name):
    return 'Parameter %d' % INDEX[name]


def entry(name, kind, data, box, show='Show', only=None):
    """only: a handle that must be valid for this to be visible, such as IndexedEnabling/1/2/Parameter 5"""
    bounds = {'version': 2 if only else 1, 'acceptsHWFocus': 'No', 'showWhenDataModelInvalid': show, 'whenVisible': 'Always',
              'boundsType': 'Absolute', 'bounds': ' '.join('%g' % v for v in box)}
    if only:
        bounds['additionalInvalidatingHandles'] = [only]
    return {'version': 2, 'componentData': {'version': 1, 'name': name, 'type': kind, 'data': data},
            'handle remapping': {'version': 1, 'map': []}, 'bounds': bounds}


def button(pic, param, box, at=1, of=1, only=None):
    return entry(pic, 'Button', {'version': 2, 'onImage': pic + '_on.png', 'offImage': pic + '_off.png', 'buttonId': at,
                                 'numButtonsInGroup': of, 'handleName': P(param), 'gestureBehaviour': 'Instant'}, box, 'Hide', only)


def value(param, box, size, tint, only=None, side='left', weight='Regular'):
    style = {'version': 1, 'font': {'version': 1, 'name': 'Titillium Web', 'style': weight, 'height': float(size)},
             'colour': color(tint), 'justification': side + ' verticallyCentred', 'case': 'Original'}
    return entry(param.lower(), 'Label', {'version': 1, 'textStyle': style, 'type': 'Value', 'handleName': P(param)}, box, 'Hide', only)


def picture(name, box, only):
    return entry(name, 'Image', {'version': 2, 'imageType': 'Regular', 'colour': '0', 'image': name + '.png'}, box, 'Show', only)


def buttons(page):
    return [button(page + '_' + b['id'], b['param'], b['box'], b.get('at', 1), b.get('of', 1),
                   'IndexedEnabling/%d/2/%s' % (b['browsing'], P('Browsing')) if 'browsing' in b else None) for b in L[page]['buttons']]


def top(second):
    return [value('Status', L['status'][:4], L['status'][4], 'champagne'), value(second, L['line2'][:4], L['line2'][4], 'orchid')]


# PADS. The lowest note sits at the bottom left, like the pads themselves
c, g = L['pads']['cards'], L['pads']['cards']['glow']
pads = top('Last Cut')
for i in range(c['cols'] * c['rows']):
    x, y = c['x'] + i % c['cols'] * c['dx'], c['y'] + (c['rows'] - 1 - i // c['cols']) * c['dy']
    pads += [value('Card Note %d' % (i + 1), (x + 14, y + 8, c['w'] - 24, 30), 23, 'orchid'),
             value('Card Name %d' % (i + 1), (x + 14, y + 38, c['w'] - 24, 38), 26, 'champagne'),
             button('card', 'Card %d' % (i + 1), (x - g, y - g, c['w'] + 2 * g, c['h'] + 2 * g))]
pads += [value('Pads Page', L['pads']['page'][:4], L['pads']['page'][4], 'champagne', side='horizontallyCentred')] + buttons('pads')

# VIDEOS
r, g = L['videos']['rows'], L['videos']['rows']['glow']
videos = top('Folder')
for i in range(r['count']):
    y, kind = r['y'] + i * r['dy'], P('Row Kind %d' % (i + 1))
    videos += [picture('folder', (r['x'] + 14, y + 9, 32, 32), 'IndexedEnabling/1/4/' + kind),
               picture('film', (r['x'] + 14, y + 9, 32, 32), 'RangedEnabling/2/3/4/' + kind),
               value('Row Name %d' % (i + 1), (r['x'] + 62, y, 660, r['h']), 29, 'champagne', 'RangedEnabling/1/2/4/' + kind),
               value('Row Name %d' % (i + 1), (r['x'] + 62, y, 660, r['h']), 29, 'orchid', 'IndexedEnabling/3/4/' + kind),
               value('Row Length %d' % (i + 1), (r['x'] + 726, y, 150, r['h']), 27, 'orchid', side='right')]
    videos.append(button('row', 'Row %d' % (i + 1), (r['x'] - g, y - g, r['w'] + 2 * g, r['h'] + 2 * g), only='RangedEnabling/1/2/4/' + kind))
videos += [picture('hint', (950, 206, 298, 250), 'IndexedEnabling/0/2/' + P('Browsing')),
           value('List Page', L['videos']['page'][:4], L['videos']['page'][4], 'champagne', side='horizontallyCentred')] + buttons('videos')


def tab(name, key, parts, art):
    back = {'version': 1, 'colour': color('plum'), 'image': art}
    return {'version': 1, 'tabName': name, 'fnKeyIndex': key, 'fnKeySubIndex': 0,
            'componentDefinition': {'version': 2, 'actions': [], 'backgroundData': {'version': 1, 'focussed': back, 'unfocussed': back},
                                    'ignoreMousePresses': False, 'disableCoarseDataWheel': False, 'componentsData': parts},
            'qlinkBoundsData': []}


onoff = [{'key': P(n), 'value': ['Off', 'On']} for n in ['Video', 'Browsing']]
kinds = [{'key': P('Row Kind %d' % (i + 1)), 'value': ['Empty', 'Folder', 'Video', 'Dim']} for i in range(r['count'])]
page = {'version': 1, 'componentDefinitions': {'version': 2, 'importFiles': [], 'localComponentDefinitions': []},
        'replacementStrings': onoff + [{'key': P('Scene Ends'), 'value': ['MPC screen', 'Loop', 'Hold']}] + kinds,
        'info': {'version': 1, 'type': 'CompleteDescription'}, 'tabs': [tab('PADS', 0, pads, 'pads.png'), tab('VIDEOS', 1, videos, 'videos.png')]}
json.dump({'pageData': page}, open(os.path.join(OUT, 'TUI.json'), 'w'), indent=1)

# Physical knobs 1 and 2 are "Q-Link 13" and "Q-Link 9" in this file (checked on the XL, 2026-11-24).
knobs = {'Q-Link %d' % k: -1 for k in range(1, 17)}
knobs['Q-Link 13'], knobs['Q-Link 9'] = INDEX['Video'], INDEX['Scene Ends']
json.dump({'version': 4, 'info': {'version': 1, 'type': 'CompleteDescription'},
           'Screen Mode Q-Links': {'version': 4, 'map': [{'Tab': t, 'SubTab': 1, 'Bank Direction': 'RowTopDown', 'Q-Links': knobs} for t in (1, 2)]},
           'Program Mode Q-Links': knobs}, open(os.path.join(OUT, 'Q-Links.json'), 'w'), indent=1)

try:
    from PIL import Image, ImageDraw
    import skin_art
    ball = Image.open(os.path.join(HERE, 'ball.png')).convert('RGBA')
    ImageDraw.Draw(ball).ellipse((0, 0, 599, 599), outline='#' + color('pink')[2:], width=44)   # stands out on the MPC's grey
    skin_art.track_edit_icon(ball, os.path.join(HERE, '..', 'browser_images', 'trackedit.png'))
except ImportError:
    print('Pillow is missing: the Track Edit picture was not redrawn')
print('skin: %d parts' % (len(pads) + len(videos)))
