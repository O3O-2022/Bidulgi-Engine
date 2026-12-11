"""The easy API as Lua scripts see it (Engine/Scripting/LuaPrelude.cpp) next to the C# API (Scripting/Bidulgi.Scripting).

check_api_names.py (CI) fails when a name exists in Lua but not in C#; gen_llms.py writes Docs/api/bidulgi.d.luau
(type definitions for editors and AI) from the same parse.
"""
import io
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PRELUDE = os.path.join(ROOT, 'Engine', 'Scripting', 'LuaPrelude.cpp')
CSHARP = os.path.join(ROOT, 'Scripting', 'Bidulgi.Scripting')

# GameObject members live on the object (go:Get(...)), not on a static class
OBJECT_CLASS = 'GOm'
UI_KINDS = ['Text', 'Button', 'Image', 'Panel', 'Bar', 'Toggle', 'Slider', 'Input', 'Dropdown', 'ScrollView']


def lua_api():
    """{class: {name: [param names]}} from `function Class.Name(a, b, ...)` lines of the prelude."""
    src = io.open(PRELUDE, encoding='utf-8').read()
    out = {}
    for m in re.finditer(r'^function (\w+)[.:](\w+)\(([^)]*)\)', src, re.M):
        params = [p.strip() for p in m.group(3).split(',') if p.strip()]
        out.setdefault(m.group(1), {})[m.group(2)] = params
    out.setdefault('UI', {})
    for k in UI_KINDS:  # generated in a loop in the prelude
        out['UI'][k] = ['name']
    return out


def csharp_api():
    """{class: set(names)} of public static members of every public static class, plus GameObject / component members."""
    out = {}
    for fn in sorted(os.listdir(CSHARP)):
        if not fn.endswith('.cs'):
            continue
        src = io.open(os.path.join(CSHARP, fn), encoding='utf-8').read()
        for cm in re.finditer(r'public (?:static |sealed |partial )*class (\w+)[^{]*\{', src):
            name = cm.group(1)
            body = src[cm.end():cm.end() + 60000]
            end = body.find('\npublic ')
            body = body if end < 0 else body[:end]
            names = out.setdefault(name, set())
            for mm in re.finditer(r'public (?:static )?(?:readonly )?(?:[\w<>\[\]?,. ]+?|\([\w, ]+\)) (\w+)\s*(?:\(|<|=>|\{|=|;)', body):
                names.add(mm.group(1))
    return out


# Lua class -> where the same names live in C#
CSHARP_CLASS = {'Game': 'Game', 'Audio': 'Audio', 'Physics': 'Physics', 'Input': 'Input', 'UI': 'UI', 'Vector3': 'Vector3', 'Settings': 'Settings', 'Subtitle': 'Subtitle', 'Save': 'Save', 'Debug': 'Debug',
                'GOm': 'GameObject', 'Sound': 'Sound', 'Events': 'Events', 'Ragdoll': 'Ragdoll'}
# Lua-side conveniences with no C# twin (a Lua-only name is allowed only when listed here)
LUA_ONLY = {
    'Vector3': {'Dot', 'Length', 'Distance', 'Normalized', 'Lerp'},   # C# has System.Numerics.Vector3 (Dot, Length, Distance, Normalize, Lerp)
    'Input': {'Action', 'Value'},                                    # Input.Action / Value<T> exist; Lua has no generics
    'Game': set(),
    'GOm': {'Get', 'Has', 'Call'},                                   # GetComponent<T>() / HasComponent / the generated component classes
    'Sound': {'Stop', 'IsPlaying'},
}
