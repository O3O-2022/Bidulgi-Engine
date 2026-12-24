"""Editor tools for Bidulgi Engine projects (QUEUE 5-4). Put *.py files in the project's Tools/ folder.

    import bdg

    @bdg.menu("Tools/Line up enemies")
    def line_up():
        with bdg.undo("Line up enemies"):          # one undo step
            for i, go in enumerate(bdg.find_all(component="Health")):
                go.set("pos", [i * 2, 0, 0])

    @bdg.validator
    def no_nameless():
        return [bdg.problem("An object has no name", "Hard to find", go) for go in bdg.find_all() if not go.name]

The editor runs this file with the Python installed on the PC, as a separate process, and talks to it with one JSON
line per message. A script that crashes or hangs cannot take the editor down.
"""
import contextlib
import importlib.util
import io
import json
import os
import sys
import traceback

__all__ = ["menu", "validator", "undo", "selection", "find_all", "find", "spawn", "delete", "problem", "log", "GameObject"]

_menus = []       # (label, function, file)
_validators = []  # (function, file)
_wire = None      # the protocol's output
_wire_in = None
_next = 0


def menu(label):
    """Adds the function to the editor's Tools menu."""
    def add(fn):
        _menus.append((label, fn, fn.__code__.co_filename))
        return fn
    return add


def validator(fn):
    """The function returns (or yields) problems; they are listed in the Problems tab."""
    _validators.append((fn, fn.__code__.co_filename))
    return fn


def _send(**message):
    _wire.write(json.dumps(message, ensure_ascii=False) + "\n")
    _wire.flush()


def _call(method, **params):
    global _next
    _next += 1
    _send(id=_next, method=method, **params)
    line = _wire_in.readline()
    if not line:
        raise SystemExit("the editor closed the connection")
    reply = json.loads(line)
    if "error" in reply:
        raise RuntimeError(reply["error"])
    return reply.get("result")


class GameObject:
    def __init__(self, data):
        self.id = data["id"]
        self.name = data["name"]
        self.components = data.get("components", [])

    def get(self, path):
        """get("Health.hp"), get("pos")"""
        return _call("get", target=self.id, path=path)

    def set(self, path, value):
        """set("Health.hp", 20), set("pos", [1, 0, 2]), set("name", "Boss")"""
        _call("set", target=self.id, path=path, value=value)
        if path == "name":
            self.name = value

    def add_component(self, type):
        _call("addcomp", target=self.id, type=type)
        self.components.append(type)

    def delete(self):
        _call("del", target=self.id)

    def __repr__(self):
        return "GameObject(%r, %r)" % (self.id, self.name)


def find_all(name=None, component=None):
    """Objects of the open scene; name may use * and ?."""
    return [GameObject(d) for d in _call("find", name=name or "", component=component or "")]


def find(name):
    found = find_all(name)
    return found[0] if found else None


def selection():
    return [GameObject(d) for d in _call("selection")]


def spawn(what, position=None):
    """spawn("Prefabs/Tree.prefab", [1, 0, 2]) or spawn("Marker") for an empty object."""
    return GameObject(_call("spawn", what=what, position=list(position) if position is not None else None))


def delete(go):
    go.delete()


@contextlib.contextmanager
def undo(name):
    """Everything inside is one undo step."""
    _call("undo.begin", label=name)
    try:
        yield
    finally:
        _call("undo.end")


def problem(what, effect="", target=None):
    return {"what": str(what), "effect": str(effect), "target": target.id if isinstance(target, GameObject) else (target or "")}


def log(*parts):
    _send(method="log", level="info", text=" ".join(str(p) for p in parts))


class _Log(io.TextIOBase):
    """print() and tracebacks go to the editor's Console."""
    def __init__(self, level):
        self.level, self.rest = level, ""

    def writable(self):
        return True

    def write(self, text):
        self.rest += text
        *lines, self.rest = self.rest.split("\n")
        for line in lines:
            _send(method="log", level=self.level, text=line)
        return len(text)


def _report(error, tools, fallback):
    """One line "file:line: what" at the deepest frame inside the project's Tools folder."""
    file, line = fallback, 1
    if isinstance(error, SyntaxError) and error.filename:
        file, line = error.filename, error.lineno or 1
    else:
        for frame in traceback.extract_tb(error.__traceback__):
            if os.path.normcase(os.path.abspath(frame.filename)).startswith(os.path.normcase(tools) + os.sep):
                file, line = frame.filename, frame.lineno
    name = os.path.relpath(file, os.path.dirname(tools)).replace("\\", "/")
    _send(method="error", text="%s:%d: %s: %s" % (name, line, type(error).__name__, error))


def _uses_bdg(path):
    try:
        with open(path, encoding="utf-8-sig", errors="replace") as f:
            text = f.read()
    except OSError:
        return False
    return any(l.lstrip().startswith(("import bdg", "from bdg")) for l in text.splitlines())


def _main(argv):
    global _wire, _wire_in
    mode, tools = argv[1], os.path.abspath(argv[2])
    _wire = io.TextIOWrapper(os.fdopen(os.dup(sys.stdout.fileno()), "wb"), encoding="utf-8", newline="\n")
    _wire_in = io.TextIOWrapper(os.fdopen(os.dup(sys.stdin.fileno()), "rb"), encoding="utf-8")
    sys.stdout, sys.stderr, sys.stdin = _Log("info"), _Log("error"), io.StringIO()
    sys.modules["bdg"] = sys.modules[__name__]
    sys.dont_write_bytecode = True
    sys.path.insert(0, tools)
    for file in sorted(os.listdir(tools)):
        path = os.path.join(tools, file)
        if not file.endswith(".py") or file == "bdg.py" or not _uses_bdg(path):
            continue
        try:
            spec = importlib.util.spec_from_file_location("bdg_tool_" + file[:-3], path)
            spec.loader.exec_module(importlib.util.module_from_spec(spec))
        except BaseException as error:  # one broken file does not hide the others
            _report(error, tools, path)
    if mode == "list":
        for label, _, file in _menus:
            _send(method="menu", label=label, file=file)
        _send(method="validators", count=len(_validators))
    elif mode == "run":
        for label, fn, file in _menus:
            if label == argv[3]:
                try:
                    fn()
                except BaseException as error:
                    _report(error, tools, file)
                break
        else:
            _send(method="error", text="Tools: no menu item %r" % argv[3])
    elif mode == "validate":
        for fn, file in _validators:
            try:
                for p in fn() or []:
                    p = p if isinstance(p, dict) else problem(p)
                    _send(method="problem", file=os.path.basename(file), **p)
            except BaseException as error:
                _report(error, tools, file)
    _send(method="done")


if __name__ == "__main__":
    _main(sys.argv)
