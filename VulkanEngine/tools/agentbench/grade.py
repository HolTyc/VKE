"""Private acceptance checks. This file stays outside every trial project."""
import json
import math
import re


def grade(root, name, original):
    def read(rel):
        return json.loads((root / rel).read_text())

    main = read('scenes/main.scene')
    if read('project.json')['mainScene'] != 'scenes/main.scene':
        return False
    entities = main['entities']
    ids = [e['id'] for e in entities if 'id' in e]
    if len(set(ids)) != len(ids):
        return False

    def find(label, scene=main):
        return next(e for e in scene['entities'] if e.get('name') == label)

    def props(e, script):
        return next(s['props'] for s in e['scripts'] if s['type'] == script)

    def solid(e):
        c = e['collider']
        return c.get('shape', 'box') == 'box' and not c.get('trigger')

    def at(e):
        return e['transform']['position']

    def scale(e):
        return e['transform']['scale']

    def coin(e):
        return e.get('prefab') == 'prefabs/Coin.prefab'

    def point(e):
        return at(next(iter(e['overrides'].values())))

    if name == 'bridge':
        bridge = find('Bridge')
        color = bridge['sprite']['color']
        return (all(e in entities for e in original['entities']) and len(entities) == 17 and
                at(bridge) == [2, 1.8, 0] and scale(bridge)[:2] == [2.5, .3] and
                solid(bridge) and 'rigidBody' not in bridge and min(color[1:3]) > color[0] and
                any(coin(e) and point(e) == [2, 2.5, 0] for e in entities))
    if name in ('lift', 'repair-lift'):
        lift = find('Lift')
        p = props(lift, 'Lift')
        return (lift['rigidBody']['kinematic'] and solid(lift) and at(lift) == [7, -1.8, 0] and
                (p['travel'], p['seconds']) == (([-4, 0, 0], 3) if name == 'lift' else ([0, 3, 0], 2.5)))
    if name == 'practice':
        scene = read('scenes/practice.scene')
        return (main == original and scene['entities'] == [
            e for e in entities if e.get('name') != 'Lift' and (not coin(e) or point(e)[0] < 0)])
    if name == 'controls':
        actions = read('project.json')['input']
        return ({'J', 'A', 'Left', 'PadLeft', 'LeftStickLeft'} <= set(actions['move_x']['negative']) and
                {'L', 'D', 'Right', 'PadRight', 'LeftStickRight'} <= set(actions['move_x']['positive']) and
                {'K', 'Space', 'W', 'Up', 'PadA'} <= set(actions['jump']) and
                props(find('Player'), 'Player') == dict(speed=6, jump=10))
    if name == 'huddle':
        for label, x, speed, i in [('Blue', -2, -90, 2), ('Green', 2, 45, 1)]:
            e = find(label)
            c = e['sprite']['color'][:3]
            if at(e) != [x, 2, 0] or props(e, 'Spinner')['speed'] != speed or c.index(max(c)) != i:
                return False
        return find('Spinner') == find('Spinner', original)
    if name == 'collectible':
        e = find('Coin', read('prefabs/Coin.prefab'))
        c = e['sprite']['color']
        return (main == original and scale(e)[:2] == [1, 1] and e['sprite']['texture'] == 'assets/coin.tga' and
                e['collider']['trigger'] and c[2] > max(c[:2]))
    if name == 'join':
        p = props(find('Network', read('scenes/client.scene')), 'NetPlayer')
        return main == original and not p['host'] and p['joinPin'] == '127.0.0.1:47777'
    if name == 'arena':
        script = (root / 'scripts/NetPlayer.cpp').read_text()
        return (props(find('Network'), 'NetPlayer')['moveSpeed'] == 7 and scale(find('Ground')) == [36, 1, 36]
                and '17.5' in script and '8.5f' not in script and 'network().host()' in script and
                'network().join(' in script)
    if name == 'repair-player':
        return (props(find('Player'), 'Player') == dict(speed=5, jump=9.5) and
                re.search(r'input\(\).pressed\("jump"\)', (root / 'scripts/Player.cpp').read_text()) is not None)
    if name == 'spot':
        e = find('Key')
        l = e['light']
        return (at(e) == [0, 5, 0] and e['transform']['rotation'][0] == -90 and
                l['type'] == 'spot' and l['color'][0] > l['color'][2] and
                [l['range'], l['innerAngle'], l['outerAngle']] == [12, 15, 25])
    if name == 'walls':
        return all(solid(find(e['name'])) and find(e['name'])['transform'] == e['transform']
                   for e in original['entities'] if e['name'].startswith('Wall '))
    if name == 'marble':
        e = find('Sphere')
        return (e['transform'] == find('Sphere', original)['transform'] and e['rigidBody']['mass'] == 2 and
                e['collider']['shape'] == 'sphere' and e['collider']['bounciness'] == .7)
    if name == 'overhead':
        e = find('Overhead')
        return (at(e) == [0, 12, 0] and e['transform']['rotation'][0] == -90 and
                e['camera']['primary'] is False and e['camera']['fov'] == 55 and find('Main Camera')['camera']['primary'])
    if name == 'stairs':
        for i in range(1, 5):
            e = find(f'Step{i}')
            if not (solid(e) and e['meshRenderer']['mesh'] == 'primitive:cube' and
                    scale(e)[0] == 2 and at(e)[::2] == [6, i] and
                    math.isclose(at(e)[1] + scale(e)[1] / 2, .2 * i, abs_tol=.0001)):
                return False
        return True
    if name == 'barricade':
        path = 'prefabs/Barrier.prefab'
        e = read(path)['entities'][0]
        return (solid(e) and scale(e) == [3, 1, .3] and e['meshRenderer']['mesh'] == 'primitive:cube' and
                sorted(point(it) for it in entities if it.get('prefab') == path) == [[-3, .5, -4], [3, .5, -4]])
    raise ValueError(f'No check for {name}')
