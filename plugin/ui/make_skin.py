#!/usr/bin/env python3
"""Write ../skins/TUI.json and Q-Links.json from layout.json and build/params.json, and the round Track Edit picture.

    make_skin.py SDK_FOLDER       (needs Pillow, and a native build first for build/params.json)

What the MPC taught us (Scratchivision and MPC Chess, on the XL and Live III): fixed text must be part of a picture,
because Text labels never draw. Anything drawn over a button kills its taps, so buttons carry their own captions.
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'skins')
sys.path.insert(0, os.path.join(sys.argv[1], 'tools'))
L = json.load(open(os.path.join(HERE, 'layout.json')))
T = json.load(open(os.path.join(HERE, '..', '..', 'theme', 'tokens.json')))
for page in ('play', 'look', 'layer'):
    L[page]['buttons'] += L['pad']['buttons']
INDEX = {p['name']: p['index'] for p in json.load(open(os.path.join(HERE, '..', 'build', 'params.json')))['params']}


# The preview is drawn by the video program, over the frame on our pages. A page starts 110 pixels down the MPC's screen.
spot = re.search(r'TUBE_PREVIEW (\d+), (\d+), (\d+), (\d+)', open(os.path.join(HERE, '..', 'src', 'tube_link.h')).read())
x, y, w, h = map(int, spot.groups())
if [x, y - 110, w, h] != L['preview']:
    sys.exit('layout.json says the preview is at %s, tube_link.h says %s' % (L['preview'], [x, y - 110, w, h]))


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


def slider(param, box, only=None, across=False):
    return entry(param.lower(), 'Slider', {'version': 3, 'sliderType': 'TrackAndThumb', 'direction': 'Horizontal' if across else 'Vertical', 'thumbImage': 'grip.png' if across else 'thumb.png',
                                           'thumbTrackVisible': False, 'revealedImage': '', 'handleName': P(param)}, box, 'Hide', only)


def pad(name, x, y, box, puck):
    return entry(name, 'XYPad', {'version': 1, 'xPositionHandle': P(x), 'yPositionHandle': P(y), 'image': puck + '.png'}, box)


def only(b):   # when a button or some words are there at all
    if 'browsing' in b:
        return 'IndexedEnabling/%d/2/%s' % (b['browsing'], P('Browsing'))
    if 'videos' in b:   # the selected pad has this many videos or more, out of 0 to 4
        return ('IndexedEnabling/4/5/' if b['videos'] == 4 else 'RangedEnabling/%d/4/5/' % b['videos']) + P('Videos')


def buttons(page):
    return [picture(page + '_' + w['id'], w['box'], only(w)) for w in L[page].get('words', [])] + \
           [button(page + '_' + b['id'], b['param'], b['box'], b.get('at', 1), b.get('of', 1), only(b)) for b in L[page]['buttons']]


def top(second):
    return [value('Status', L['status'][:4], L['status'][4], 'champagne'), value(second, L['line2'][:4], L['line2'][4], 'orchid')]


# PADS. A01 sits at the bottom left, like the pads themselves
c, g = L['pads']['cards'], L['pads']['cards']['glow']
pads = top('Last Cut')
for i in range(c['cols'] * c['rows']):
    x, y = c['x'] + i % c['cols'] * c['dx'], c['y'] + (c['rows'] - 1 - i // c['cols']) * c['dy']
    pads += [value('Card Note %d' % (i + 1), (x + 12, y + 6, c['w'] - 20, 32), 28, 'orchid'),
             value('Card Name %d' % (i + 1), (x + 12, y + 39, c['w'] - 20, 36), 32, 'champagne'),
             value('Card More %d' % (i + 1), (x + 12, y + 74, c['w'] - 20, 36), 32, 'champagne'),
             button('card', 'Card %d' % (i + 1), (x - g, y - g, c['w'] + 2 * g, c['h'] + 2 * g))]
pads += [value('Pads Page', L['pads']['page'][:4], L['pads']['page'][4], 'champagne', side='horizontallyCentred')] + buttons('pads')

# The selected pad's videos, by name, on VIDEOS, PLAY, LOOK and LAYER. A tap picks the one those pages change. Only the
# ones the pad has are buttons: the names lie under them, and are dim where there's no video.
def takes():
    t, parts = L['takes'], []
    for k in range(4):
        y, n = t['y'] + k * t['dy'], P('Videos')
        there = ('IndexedEnabling/4/5/' if k == 3 else 'RangedEnabling/%d/4/5/' % (k + 1)) + n
        gone = ('IndexedEnabling/0/5/' if k == 0 else 'RangedEnabling/0/%d/5/' % k) + n
        name = (t['x'] + t['name'], y, t['w'] - t['name'] - 12, t['h'])   # after the number, which is part of the page's picture
        parts += [value('Video Name %d' % (k + 1), name, 32, 'champagne', there), value('Video Name %d' % (k + 1), name, 32, 'orchid', gone),
                  button('take', 'Video Number', (t['x'] - t['glow'], y - t['glow'], t['w'] + 2 * t['glow'], t['h'] + 2 * t['glow']), k, 4, there)]
    return parts


# VIDEOS
r, g = L['videos']['rows'], L['videos']['rows']['glow']
ICON = 136   # an icon's picture is this wide, most of it clear: the MPC draws no picture of fewer than 4096 pixels
# The top is the same on all four pad pages: the pad, then what's going on. Here the folder's name sits over its list
v = L['videos']
videos = [value('Pad Title', L['status'][:4], L['status'][4], 'champagne'), value('Status', v['status'][:4], v['status'][4], 'orchid'),
          picture('folder', v['folderIcon'][:2] + [ICON, 32], None), value('Folder', v['folder'][:4], v['folder'][4], 'orchid')] + takes()
for i in range(r['count']):
    y, kind = r['y'] + i * r['dy'], P('Row Kind %d' % (i + 1))
    # kinds: 0 empty, 1 dim, 2 folder, 3 video, 4 up
    icon, name = (r['x'] + 14, y + (r['h'] - 32) // 2, ICON, 32), (r['x'] + 60, y, r['w'] - 60 - 122, r['h'])
    videos += [picture('up', icon, 'IndexedEnabling/4/5/' + kind), picture('folder', icon, 'IndexedEnabling/2/5/' + kind),
               picture('film', icon, 'IndexedEnabling/1/5/' + kind), picture('film', icon, 'IndexedEnabling/3/5/' + kind),
               value('Row Name %d' % (i + 1), name, 34, 'champagne', 'RangedEnabling/2/4/5/' + kind),
               value('Row Name %d' % (i + 1), name, 34, 'orchid', 'IndexedEnabling/1/5/' + kind),
               value('Row Length %d' % (i + 1), (r['x'] + r['w'] - 120, y, 106, r['h']), 30, 'orchid', side='right')]
    videos.append(picture('row_on', (r['x'] - g, y - g, r['w'] + 2 * g, r['h'] + 2 * g), 'IndexedEnabling/1/2/' + P('Row %d' % (i + 1))))
# One see-through touch pad over the whole list: the plugin works out which row was tapped, or how far to scroll
videos.append(pad('list', 'Touch X', 'Touch Y', (r['x'], r['y'], r['w'], r['dy'] * (r['count'] - 1) + r['h']), 'nib'))
some = 'IndexedEnabling/1/2/' + P('Scrolls')
videos += [picture('track', L['videos']['slider'], some), slider('Scroll', L['videos']['slider'], some),
           value('List Page', L['videos']['page'][:4], L['videos']['page'][4], 'orchid', side='right')] + buttons('videos')


# PLAY, LOOK and LAYER: the settings of the pad that was hit last
def settings(page):
    s, parts = L['sliders'], [value('Pad Title', L['status'][:4], L['status'][4], 'champagne'), value('Status', L['line2'][:4], L['line2'][4], 'orchid')]
    step = L[page].get('step', 'Nudge')
    for param, _, nudge, y in L[page]['sliders']:
        parts += [button('less', '%s %d' % (step, nudge), (s['less'][0], y, s['less'][1], s['h'])), slider(param, (s['bar'][0], y, s['bar'][1], s['h']), across=True),
                  button('more', '%s %d' % (step, nudge + 1), (s['more'][0], y, s['more'][1], s['h'])),
                  value(param, (s['value'][0], y, s['value'][1], s['h']), s['value'][2], 'champagne', side='right')]
    return parts + takes() + buttons(page)


play = settings('play')
look = settings('look') + [pad('position', 'Position X', 'Position Y', L['look']['position'], 'puck')]
layer = settings('layer')


def tab(name, key, parts, art):
    back = {'version': 1, 'colour': color('plum'), 'image': art}
    return {'version': 1, 'tabName': name, 'fnKeyIndex': key, 'fnKeySubIndex': 0,
            'componentDefinition': {'version': 2, 'actions': [], 'backgroundData': {'version': 1, 'focussed': back, 'unfocussed': back},
                                    'ignoreMousePresses': False, 'disableCoarseDataWheel': False, 'componentsData': parts},
            'qlinkBoundsData': []}


onoff = [{'key': P(n), 'value': ['Off', 'On']} for n in ['Video', 'Browsing', 'Scrolls', 'Preview'] + ['Row %d' % (i + 1) for i in range(r['count'])]]
kinds = [{'key': P('Row Kind %d' % (i + 1)), 'value': ['Empty', 'Dim', 'Folder', 'Video', 'Up']} for i in range(r['count'])]
page = {'version': 1, 'componentDefinitions': {'version': 2, 'importFiles': [], 'localComponentDefinitions': []},
        'replacementStrings': onoff + [{'key': P('Scene Ends'), 'value': ['MPC screen', 'Loop', 'Hold']}, {'key': P('Play Style'), 'value': ['One shot', 'Loop', 'Freeze', 'While held']},
                                         {'key': P('Video Number'), 'value': ['1', '2', '3', '4']}, {'key': P('Goes In As'), 'value': ['Replace', 'Add', 'Add', 'Add']}, {'key': P('Videos'), 'value': ['0', '1', '2', '3', '4']},
                                         {'key': P('Each Hit'), 'value': ['Cycle', 'Velocity', 'Random']}, {'key': P('Key'), 'value': ['Off', 'Green', 'Blue', 'Black', 'White']}, {'key': P('Behind'), 'value': ['Black', 'White', 'Pink', 'MPC']}] + kinds,
        'info': {'version': 1, 'type': 'CompleteDescription'}, 'tabs': [tab('PADS', 0, pads, 'pads.png'), tab('VIDEOS', 1, videos, 'videos.png'),
                                                                         tab('PLAY', 2, play, 'play.png'), tab('LOOK', 3, look, 'look.png'), tab('LAYER', 4, layer, 'layer.png')]}
json.dump({'pageData': page}, open(os.path.join(OUT, 'TUI.json'), 'w'), indent=1)

# Physical knobs 1 and 2 are "Q-Link 13" and "Q-Link 9" in this file (checked on the XL, 2026-11-24).
def knobs(*names):   # down the first column, then the second
    k = {'Q-Link %d' % n: -1 for n in range(1, 17)}
    for n, name in zip((13, 9, 5, 1, 14, 10, 6, 2), names):
        k['Q-Link %d' % n] = INDEX[name]
    return k


tabs = [knobs('Video', 'Preview'), knobs('Video', 'Preview'), knobs('Start', 'Stop', 'Speed', 'Play Style'), knobs('Color', 'After Dark', 'Zoom', 'Position X', 'Position Y'),
        knobs('Layer', 'Mute Group', 'Key', 'Key Amount', 'Key Softness', 'Behind')]
json.dump({'version': 4, 'info': {'version': 1, 'type': 'CompleteDescription'},
           'Screen Mode Q-Links': {'version': 4, 'map': [{'Tab': t, 'SubTab': 1, 'Bank Direction': 'RowTopDown', 'Q-Links': k} for t, k in enumerate(tabs, 1)]},
           'Program Mode Q-Links': tabs[0]}, open(os.path.join(OUT, 'Q-Links.json'), 'w'), indent=1)

try:
    from PIL import Image, ImageDraw
    import skin_art
    ball = Image.open(os.path.join(HERE, 'ball.png')).convert('RGBA')
    ImageDraw.Draw(ball).ellipse((0, 0, 599, 599), outline='#' + color('pink')[2:], width=44)   # stands out on the MPC's grey
    skin_art.track_edit_icon(ball, os.path.join(HERE, '..', 'browser_images', 'trackedit.png'))
except ImportError:
    print('Pillow is missing: the Track Edit picture was not redrawn')
print('skin: %d parts' % (len(pads) + len(videos) + len(play) + len(look) + len(layer)))
