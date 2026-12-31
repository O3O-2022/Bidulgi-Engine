#!/usr/bin/env python3
"""Makes the skinned test character of the web skinning check (tools/web/check.ps1 -Game skin): a tall strip of 2,400 vertices (4,606
triangles) hung on three joints (hip, knee, head), with a looping clip "Sway" that bends it. Standard library only; writes a .gltf
with an embedded buffer.   python tools/web/gen_skin_gltf.py <out.gltf>"""
import base64, json, math, struct, sys

COLS, ROWS = 40, 60
W, H = 0.6, 2.0

def main(path):
    pos, nrm, joints, weights, idx = [], [], [], [], []
    for r in range(ROWS):
        y = H * r / (ROWS - 1)
        for c in range(COLS):
            x = -W / 2 + W * c / (COLS - 1)
            pos.append((x, y, 0.0))
            nrm.append((0.0, 0.0, 1.0))
            t = y / H * 2.0                    # 0..2: joint 0 (y 0), joint 1 (y 1), joint 2 (y 2)
            j = min(int(t), 1)
            f = t - j
            joints.append((j, j + 1, 0, 0))
            weights.append((1.0 - f, f, 0.0, 0.0))
    for r in range(ROWS - 1):
        for c in range(COLS - 1):
            a = r * COLS + c
            idx += [a, a + 1, a + COLS, a + 1, a + COLS + 1, a + COLS]
    buf = bytearray()
    views, acc = [], []
    def add(data):
        while len(buf) % 4:
            buf.append(0)
        views.append({"buffer": 0, "byteOffset": len(buf), "byteLength": len(data)})
        buf.extend(data)
        return len(views) - 1
    def accessor(view, comp, count, typ, mn=None, mx=None):
        a = {"bufferView": view, "componentType": comp, "count": count, "type": typ}
        if mn is not None:
            a["min"], a["max"] = mn, mx
        acc.append(a)
        return len(acc) - 1
    n = len(pos)
    P = accessor(add(struct.pack("<%df" % (n * 3), *[c for v in pos for c in v])), 5126, n, "VEC3", [-W / 2, 0, 0], [W / 2, H, 0])
    N = accessor(add(struct.pack("<%df" % (n * 3), *[c for v in nrm for c in v])), 5126, n, "VEC3")
    J = accessor(add(struct.pack("<%dH" % (n * 4), *[c for v in joints for c in v])), 5123, n, "VEC4")
    WT = accessor(add(struct.pack("<%df" % (n * 4), *[c for v in weights for c in v])), 5126, n, "VEC4")
    I = accessor(add(struct.pack("<%dI" % len(idx), *idx)), 5125, len(idx), "SCALAR")
    ibm = []
    for y in (0.0, 1.0, 2.0):                 # inverse bind: undo the joint's rest translation
        ibm += [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -y, 0, 1]
    IB = accessor(add(struct.pack("<48f", *ibm)), 5126, 3, "MAT4")
    # clip: the knee and the head bend one way at t = 0, the other way at t = 1, back at t = 2 (rotations about z)
    times = [0.0, 1.0, 2.0]
    T = accessor(add(struct.pack("<3f", *times)), 5126, 3, "SCALAR", [0], [2])
    def rot(deg):
        h = math.radians(deg) / 2
        return (0.0, 0.0, math.sin(h), math.cos(h))
    knee = [rot(25), rot(-25), rot(25)]
    head = [rot(-35), rot(35), rot(-35)]
    K = accessor(add(struct.pack("<12f", *[c for q in knee for c in q])), 5126, 3, "VEC4")
    Hd = accessor(add(struct.pack("<12f", *[c for q in head for c in q])), 5126, 3, "VEC4")
    nodes = [{"name": "Body", "mesh": 0, "skin": 0}, {"name": "Hip", "children": [2]}, {"name": "Knee", "translation": [0, 1, 0], "children": [3]},
             {"name": "Head", "translation": [0, 1, 0]}]
    doc = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0, 1]}], "nodes": nodes,
           "meshes": [{"primitives": [{"attributes": {"POSITION": P, "NORMAL": N, "JOINTS_0": J, "WEIGHTS_0": WT}, "indices": I}]}],
           "skins": [{"joints": [1, 2, 3], "inverseBindMatrices": IB}],
           "animations": [{"name": "Sway", "samplers": [{"input": T, "output": K}, {"input": T, "output": Hd}],
                           "channels": [{"sampler": 0, "target": {"node": 2, "path": "rotation"}}, {"sampler": 1, "target": {"node": 3, "path": "rotation"}}]}],
           "accessors": acc, "bufferViews": views,
           "buffers": [{"byteLength": len(buf), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(buf)).decode()}]}
    with open(path, "w", newline="\n") as f:
        json.dump(doc, f, separators=(",", ":"))
    print("wrote", path, n, "vertices", len(idx) // 3, "triangles")

if __name__ == "__main__":
    main(sys.argv[1])
