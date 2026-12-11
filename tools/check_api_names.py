"""CI: the easy API has the same names in Lua and C# (queue 5-3b). Exit 1 when a Lua name has no C# twin."""
import sys

import lua_api


def main():
    lua = lua_api.lua_api()
    cs = lua_api.csharp_api()
    bad = []
    rows = 0
    for cls, fns in sorted(lua.items()):
        twin = lua_api.CSHARP_CLASS.get(cls)
        if twin is None:
            continue  # internal helper tables
        have = cs.get(twin, set())
        for name in sorted(fns):
            rows += 1
            if name in have or name in lua_api.LUA_ONLY.get(cls, set()):
                continue
            bad.append(f'{cls}.{name}: not in C# {twin}')
    # the Lua names that matter most for scripts that move between languages
    for must in ('Game.Find', 'Game.FindAll', 'Game.Spawn', 'Game.Destroy', 'Audio.Play', 'Physics.Raycast', 'Physics.OverlapSphere',
                 'Input.Pressed', 'UI.Text', 'UI.Button'):
        c, n = must.split('.')
        if n not in lua.get(c, {}):
            bad.append(f'{must}: missing in Lua')
    for line in bad:
        print('api names:', line)
    print(f'api names: {rows} Lua names checked against C#, {len(bad)} problem(s)')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
