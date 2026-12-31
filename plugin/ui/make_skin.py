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


def entry(name, kind, data, box, show='Show', only=None, when='Always'):
    """only: a handle that must be valid for this to be visible, such as IndexedEnabling/1/2/Parameter 5.
    when: 'Always', or 'WhenFocussed' for a part that is only there while its component has the wheel."""
    bounds = {'version': 2 if only else 1, 'acceptsHWFocus': 'No', 'showWhenDataModelInvalid': show, 'whenVisible': when,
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


def picture(name, box, only, when='Always'):
    return entry(name, 'Image', {'version': 2, 'imageType': 'Regular', 'colour': '0', 'image': name + '.png'}, box, 'Show', only, when)


def slider(param, box, only=None, across=False):
    return entry(param.lower(), 'Slider', {'version': 3, 'sliderType': 'TrackAndThumb', 'direction': 'Horizontal' if across else 'Vertical', 'thumbImage': 'grip.png' if across else 'thumb.png',
                                           'thumbTrackVisible': False, 'revealedImage': '', 'handleName': P(param)}, box, 'Hide', only)


def pad(name, x, y, box, puck):
    return entry(name, 'XYPad', {'version': 1, 'xPositionHandle': P(x), 'yPositionHandle': P(y), 'image': puck + '.png'}, box)


def window():   # the preview's window is a button. The video covers it while it plays, and a tap on that still arrives here
    return button('preview', 'Preview Pad', L['preview'])


def corners():   # and a button in each of its corners: which corner of the MPC's screen the preview plays in
    k = L['corners']
    x, y, w, h = L['preview']
    return [button('corner%d' % i, k['param'], (x + i % 2 * (w - k['w']), y + i // 2 * (h - k['h']), k['w'], k['h']), i, 4) for i in range(4)]


def tag(cond):   # what names the picture of a slider that comes and goes: the kind of key, or the setting it follows
    return 'when' if isinstance(cond, dict) else cond


def only(b):   # when a button or some words are there at all
    return 'IndexedEnabling/%d/4/%s' % (b['list'], P('List Shows')) if 'list' in b else None


def buttons(page):
    return [window()] + corners() + [picture(page + '_' + w['id'], w['box'], only(w)) for w in L[page].get('words', [])] + \
           [button(page + '_' + b['id'], b['param'], b['box'], b.get('at', 1), b.get('of', 1), only(b)) for b in L[page]['buttons']]


# The top is the same on every page: what's going on, and which pad is selected. The selected pad is not here -- it is
# inside the padpicker component below, which is laid over this corner so the wheel can reach it.
def top():
    return [value('Status', L['status'][:4], L['status'][4], 'champagne')]


# Where the padpicker sits, and what it holds: the selected pad's name, and the small grid with its place lit. The
# page's own picture has that grid with nothing lit; each of the 16 places has a picture of the whole grid, so none is
# too small for the MPC to draw. A component's parts are placed against its own corner, so everything here is offset.
PICKER = tuple(L['where']['box'])


def picker_parts():
    w, dx, dy = L['where'], PICKER[0], PICKER[1]
    r, g = w['ring'], w['glow']
    return [value('Video Name 1', (w['name'][0] - dx, w['name'][1] - dy, w['name'][2], w['name'][3]), w['name'][4], 'champagne', side='right')] + \
        [picture('place%d' % n, (w['x'] - dx, w['y'] - dy, w['size'], w['size']), 'IndexedEnabling/%d/17/%s' % (n, P('Pad Place'))) for n in range(1, 17)] + \
        [picture('padring', (r[0] - g - dx, r[1] - g - dy, r[2] + 2 * g, r[3] + 2 * g), None, 'WhenFocussed')]


# PADS. A01 sits at the bottom left, like the pads themselves
c, g = L['pads']['cards'], L['pads']['cards']['glow']
pads = top() + [value('Last Cut', L['line2'][:4], L['line2'][4], 'orchid')]
for i in range(c['cols'] * c['rows']):
    x, y = c['x'] + i % c['cols'] * c['dx'], c['y'] + (c['rows'] - 1 - i // c['cols']) * c['dy']
    pads += [value('Card Note %d' % (i + 1), (x + 12, y + 6, c['w'] - 20, 32), 28, 'orchid'),
             value('Card Name %d' % (i + 1), (x + 12, y + 39, c['w'] - 20, 36), 32, 'champagne'),
             value('Card More %d' % (i + 1), (x + 12, y + 74, c['w'] - 20, 36), 32, 'champagne'),
             button('card', 'Card %d' % (i + 1), (x - g, y - g, c['w'] + 2 * g, c['h'] + 2 * g)),
             # on top of the pad's own button, so a tap on it is only for this one. Not there on an empty pad
             button('play', 'Card Play %d' % (i + 1), (x + c['play'][0], y + c['play'][1], c['play'][2], c['play'][3]), only='IndexedEnabling/1/2/' + P('Card Filled %d' % (i + 1)))]
pads += [value('Pads Page', L['pads']['page'][:4], L['pads']['page'][4], 'champagne', side='horizontallyCentred')] + buttons('pads')

# VIDEOS
r, g = L['videos']['rows'], L['videos']['rows']['glow']
ICON = 136   # an icon's picture is this wide, most of it clear: the MPC draws no picture of fewer than 4096 pixels
v, w = L['videos'], L['videos']['ring']
pointer = P('List Pointer')   # what the wheel points at: 0 nothing, 1 to 8 a row, 9 and 10 a button above the list
# The ring lies under the buttons and shows round them: a picture on top of a button would catch its taps
videos = top() + [picture('folder', v['folderIcon'][:2] + [ICON, 32], None), value('Folder', v['folder'][:4], v['folder'][4], 'orchid')] + \
    [picture('ring', (w['x'] - w['glow'], w[at] - w['glow'], w['w'] + 2 * w['glow'], w['h'] + 2 * w['glow']), 'IndexedEnabling/%d/11/%s' % (n, pointer)) for n, at in ((9, 'upper'), (10, 'lower'))]
for name, k, tint in (('Video Name 2', 'name', 'champagne'), ('Video Name 3', 'more', 'champagne'), ('Video Name 4', 'info', 'orchid')):
    videos.append(value(name, v['card'][k][:4], v['card'][k][4], tint, 'IndexedEnabling/0/4/' + P('List Shows')))
videos.append(value('Get Address', v['address'][:4], v['address'][4], 'champagne', 'IndexedEnabling/3/4/' + P('List Shows')))
for i in range(r['count']):
    y, kind = r['y'] + i * r['dy'], P('Row Kind %d' % (i + 1))
    # kinds: 0 empty, 1 dim, 2 folder, 3 video, 4 up
    icon, name = (r['x'] + 14, y + (r['h'] - 32) // 2, ICON, 32), (r['x'] + 60, y, r['w'] - 60 - 122, r['h'])
    videos += [picture('up', icon, 'IndexedEnabling/4/5/' + kind), picture('folder', icon, 'IndexedEnabling/2/5/' + kind),
               picture('film', icon, 'IndexedEnabling/1/5/' + kind), picture('film', icon, 'IndexedEnabling/3/5/' + kind),
               value('Row Name %d' % (i + 1), name, 34, 'champagne', 'RangedEnabling/2/4/5/' + kind),
               value('Row Name %d' % (i + 1), name, 34, 'orchid', 'IndexedEnabling/1/5/' + kind),
               value('Row Length %d' % (i + 1), (r['x'] + r['w'] - 120, y, 106, r['h']), 30, 'orchid', side='right')]
    box = (r['x'] - g, y - g, r['w'] + 2 * g, r['h'] + 2 * g)
    videos += [picture('point', box, 'IndexedEnabling/%d/11/%s' % (i + 1, pointer)), picture('row_on', box, 'IndexedEnabling/1/2/' + P('Row %d' % (i + 1)))]
# One see-through touch pad over the whole list: the plugin works out which row was tapped, or how far to scroll
videos.append(pad('list', 'Touch X', 'Touch Y', (r['x'], r['y'], r['w'], r['dy'] * (r['count'] - 1) + r['h']), 'nib'))
some = 'IndexedEnabling/1/2/' + P('Scrolls')
videos += [picture('track', L['videos']['slider'], some), slider('Scroll', L['videos']['slider'], some),
           value('List Page', L['videos']['page'][:4], L['videos']['page'][4], 'orchid', side='right')] + buttons('videos')


# PLAY, LOOK and LAYER: the settings of the selected pad
def settings(page):
    s, c = L['sliders'], L['card']   # the card says which video is on it
    parts = top() + [value(name, c[k][:4], c[k][4], tint) for name, k, tint in (('Video Name 2', 'name', 'champagne'),
                                                                              ('Video Name 3', 'more', 'champagne'), ('Video Name 4', 'info', 'orchid'))]
    step = L[page].get('step', 'Nudge')
    for param, nudge, y, less, at, wide, more, *when in L[page].get('steppers', []):
        # one can depend on another setting. It brings its own caption then
        there = 'IndexedEnabling/%d/%d/%s' % (when[0]['at'], when[0]['of'], P(when[0]['param'])) if when else None
        if when:
            parts.append(picture('cap-' + param.lower(), (when[0]['x'], y, s['caption'][1], s['h']), there))
        parts += [button('less', '%s %d' % (step, nudge), (less, y, s['less'][1], s['h']), only=there), button('more', '%s %d' % (step, nudge + 1), (more, y, s['more'][1], s['h']), only=there),
                  value(param, (at, y, wide, s['h']), s['value'][2], 'champagne', there, side='horizontallyCentred')]
    if 'short' in L[page]:   # a slider beside something else
        k = L[page]['short']
        parts += [button('less', '%s %d' % (step, k['nudge']), (k['less'], k['y'], s['less'][1], s['h'])), slider(k['param'], (k['bar'][0], k['y'], k['bar'][1], s['h']), across=True),
                  button('more', '%s %d' % (step, k['nudge'] + 1), (k['more'], k['y'], s['more'][1], s['h'])), value(k['param'], k['value'][:4], k['value'][4], 'champagne')]
    for param, _, nudge, y, *when in L[page]['sliders']:
        # some are only there for one kind of key: 0 off, 1 to 4 a color, 5 luma. One, Loop length, only for one play
        # style, which it says itself. Either way it brings its own caption and bar, so they come and go with it
        cond = when[0] if when else None
        there = ('IndexedEnabling/%d/%d/%s' % (cond['at'], cond['of'], P(cond['param'])) if isinstance(cond, dict) else
                 {'color': 'RangedEnabling/1/4/6/', 'luma': 'IndexedEnabling/5/6/'}[cond] + P('Key')) if cond else None
        if cond:
            parts += [picture('cap-%s-%s' % (param.replace(' ', '').lower(), tag(cond)), (s['caption'][0], y, s['caption'][1], s['h']), there),
                      picture('bar-luma' if cond == 'luma' else 'bar', (s['bar'][0], y, s['bar'][1], s['h']), there)]
        parts += [button('less', '%s %d' % (step, nudge), (s['less'][0], y, s['less'][1], s['h']), only=there), slider(param, (s['bar'][0], y, s['bar'][1], s['h']), there, across=True),
                  button('more', '%s %d' % (step, nudge + 1), (s['more'][0], y, s['more'][1], s['h']), only=there),
                  value(param, (s['value'][0], y, s['value'][1], s['h']), s['value'][2], 'champagne', there, side='right')]
    return parts + buttons(page)


play = settings('play')
look = settings('look') + [pad('position', 'Position X', 'Position Y', L['look']['position'], 'puck')]
layer = settings('layer')
sound = settings('sound')


def component(parts, art, actions=(), focus=None):
    """focus: a colour to fill behind it while it has the wheel, so you can see what the wheel is pointed at."""
    back = {'version': 1, 'colour': color('plum') if art else '0', 'image': art}
    lit = dict(back, colour=color(focus)) if focus else back
    return {'version': 2, 'actions': list(actions), 'backgroundData': {'version': 1, 'focussed': lit, 'unfocussed': back},
            'ignoreMousePresses': False, 'disableCoarseDataWheel': False, 'componentsData': parts}


def tab(name, key, parts, art):
    return {'version': 1, 'tabName': name, 'fnKeyIndex': key, 'fnKeySubIndex': 0, 'componentDefinition': component(parts, art), 'qlinkBoundsData': []}


# The wheel only reaches a component that has the focus, and a touch gives it that. So the whole VIDEOS page is one: a touch
# anywhere on it hands it the wheel, which turns its Data, and a push on the wheel flips List Press.
browser = component(videos, '', [{'version': 1, 'onAction': 'Enter Pressed', 'handler': 'Toggle Switch', 'handleName': P('List Press'), 'additionalData': ''}])
page_of_videos = entry('browser', 'browser', {'version': 1, 'handleName': 'Data'}, (0, 0, 1280, 628))
page_of_videos['handle remapping']['map'] = [{'key': 'Data', 'value': P('List Turn')}]
page_of_videos['bounds']['acceptsHWFocus'] = 'Yes'

# The selected pad at the top right takes the wheel too, on every page, so one pad's settings lead to the next without
# going back to PADS. The name and the lit grid are *inside* it. Until 0.8.5 they were drawn by top() and this was an
# empty component laid over them, which the MPC never gave the focus to: the wheel went on turning the page's own
# setting, as if the corner had not been touched at all. The browser above it, the one that does work, has its whole
# page inside it. It goes last in each tab, over anything it overlaps.
# It draws a ring round itself while it holds the wheel (padring, WhenFocussed). Nothing else on a page shows its focus,
# and without that there is no telling a touch that landed from one that did not. A ring and not a filled background:
# the little grid is part of each page's own picture, and anything painted behind the component hides it.
picker = component(picker_parts(), '')


def pad_picker():
    e = entry('padpicker', 'padpicker', {'version': 1, 'handleName': 'Data'}, PICKER)
    e['handle remapping']['map'] = [{'key': 'Data', 'value': P('Pad Turn')}]
    e['bounds']['acceptsHWFocus'] = 'Yes'
    return e


onoff = [{'key': P(n), 'value': ['Off', 'On']} for n in ['Video', 'Browsing', 'Scrolls', 'Preview'] + ['Card Filled %d' % (i + 1) for i in range(c['cols'] * c['rows'])] + ['Row %d' % (i + 1) for i in range(r['count'])]]
kinds = [{'key': P('Row Kind %d' % (i + 1)), 'value': ['Empty', 'Dim', 'Folder', 'Video', 'Up']} for i in range(r['count'])]
page = {'version': 1, 'componentDefinitions': {'version': 2, 'importFiles': [], 'localComponentDefinitions': [{'key': 'browser', 'value': browser}, {'key': 'padpicker', 'value': picker}]},
        'replacementStrings': onoff + [{'key': P('Scene Ends'), 'value': ['MPC screen', 'Loop', 'Hold']}, {'key': P('Play Style'), 'value': ['One shot', 'Loop', 'Freeze', 'While held']}, {'key': P('Direction'), 'value': ['Forward', 'Backwards', 'Bounce']},
                                         {'key': pointer, 'value': ['None'] + [str(n) for n in range(1, 9)] + ['Upper', 'Lower']}, {'key': P('Pad Place'), 'value': ['None'] + [str(n) for n in range(1, 17)]}, {'key': P('List Shows'), 'value': ['Videos', 'Drives', 'Folder', 'Get']},
                                         {'key': P('Key'), 'value': ['Off', 'Green', 'Blue', 'Black', 'White', 'Luma']}, {'key': P('Behind'), 'value': ['Black', 'White', 'Pink', 'MPC']},
                                         {'key': P('Preview Corner'), 'value': ['Top left', 'Top right', 'Lower left', 'Lower right']}] + kinds,
        'info': {'version': 1, 'type': 'CompleteDescription'}, 'tabs': [tab('PADS', 0, pads + [pad_picker()], 'pads.png'), tab('VIDEOS', 1, [page_of_videos, pad_picker()], 'videos.png'),
                                                                         tab('PLAY', 2, play + [pad_picker()], 'play.png'), tab('LOOK', 3, look + [pad_picker()], 'look.png'),
                                                                         tab('LAYER', 4, layer + [pad_picker()], 'layer.png'), tab('SOUND', 5, sound + [pad_picker()], 'sound.png')]}
json.dump({'pageData': page}, open(os.path.join(OUT, 'TUI.json'), 'w'), indent=1)

# Physical knobs 1 and 2 are "Q-Link 13" and "Q-Link 9" in this file (checked on the XL, 2026-11-24).
def knobs(*names):   # down the first column, then the second
    k = {'Q-Link %d' % n: -1 for n in range(1, 17)}
    for n, name in zip((13, 9, 5, 1, 14, 10, 6, 2, 15, 11, 7, 3, 16, 12, 8, 4), names):
        k['Q-Link %d' % n] = INDEX[name]
    return k


tabs = [knobs('Video', 'Preview', 'Sound', 'All Sound'), knobs('Video', 'Preview', 'Sound', 'All Sound'),
        knobs('Start', 'Stop', 'Speed', 'Play Style', 'Loops', 'Direction', 'Sound', 'All Sound'),
        knobs('Color', 'Hue', 'After Dark', 'Zoom', 'Position X', 'Position Y', 'Sound', 'All Sound'),
        knobs('Layer', 'Mute Group', 'Key', 'Key Amount', 'Key Softness', 'Behind', 'Key Low', 'Key High', 'Sound', 'All Sound'),
        knobs('Sound', 'All Sound')]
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
