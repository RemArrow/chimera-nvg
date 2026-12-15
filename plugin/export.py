"""Exports the Chimera for the game: bridge / left pod / right pod as OBJ in Unreal axes, pods side by side.

    blender -b chimera_nvg.blend --factory-startup -P plugin/export.py -- <out dir>

"Left" and "right" here are the WEARER's. Unreal: X forward, Y right, Z up, cm. The origin stays the model's.
"""
import os
import sys

import bpy
from mathutils import Vector

OUT = sys.argv[sys.argv.index("--") + 1]
BUDGET = {"bridge": 8000, "pod_l": 10000, "pod_r": 10000}  # triangles
GROUPS = {"FDE_Polymer": "tan", "FDE_Anodized": "tan", "Black_Anodized": "black", "Black_Matte": "black",
          "Screw_Steel": "steel", "Lens_Coated": "glass", "Lens_Eyepiece": "glass"}


def ue(v):
    return Vector((-v.y, -v.x, v.z))  # the model's front is -Y, its -X is the wearer's right


root = bpy.data.objects["Chimera_Root"]
if root.animation_data:
    root.animation_data.action = None
root["deploy"] = 0.0
root.update_tag()
bpy.context.scene.frame_set(1)


def part_of(ob):
    while ob:
        if ob.name == "Pivot_L":  # the viewer's left seen from the front: the wearer's right
            return "pod_r"
        if ob.name == "Pivot_R":
            return "pod_l"
        ob = ob.parent
    return "bridge"


parts = {k: [] for k in BUDGET}
for ob in bpy.data.collections["Chimera"].all_objects:
    if ob.type in {"MESH", "CURVE"}:
        parts[part_of(ob)].append(ob)

for part, obs in parts.items():
    dg = bpy.context.evaluated_depsgraph_get()
    total = 0
    for ob in obs:
        me = ob.evaluated_get(dg).to_mesh()
        me.calc_loop_triangles()
        total += len(me.loop_triangles)
    ratio = min(1.0, BUDGET[part] / max(total, 1))
    if ratio < 1.0:  # thin everything dense by the same share; small parts stay as they are
        for ob in obs:
            if ob.type == "MESH" and len(ob.data.polygons) > 60:
                m = ob.modifiers.new("game", "DECIMATE")
                m.ratio = ratio
        bpy.context.view_layer.update()
        dg = bpy.context.evaluated_depsgraph_get()

    verts, norms, faces = [], [], {g: [] for g in ("tan", "black", "steel", "glass")}
    lo, hi = Vector((1e9,) * 3), Vector((-1e9,) * 3)
    for ob in obs:
        ev = ob.evaluated_get(dg)
        me = ev.to_mesh()
        me.calc_loop_triangles()
        mw = ev.matrix_world
        nm = mw.to_3x3().inverted_safe().transposed()
        points = [ue(mw @ v.co) for v in me.vertices]
        for p in points:
            lo = Vector(map(min, lo, p))
            hi = Vector(map(max, hi, p))
        flip = mw.to_3x3().determinant() < 0
        corner = me.corner_normals
        for t in me.loop_triangles:
            mat = me.materials[t.material_index] if me.materials else None
            group = GROUPS.get(mat.name if mat else "", "black")
            idx = []
            for vi, li in zip(t.vertices, t.loops):
                n = ue((nm @ Vector(corner[li].vector)).normalized())
                norms.append(n)
                verts.append(points[vi])  # a vertex per corner: the engine drops non-manifold triangles
                idx.append((len(verts), len(norms)))
            if flip:
                idx.reverse()
            faces[group].append(idx)

    with open(os.path.join(OUT, part + ".obj"), "w") as f:
        f.writelines(f"v {v.x:.4f} {v.y:.4f} {v.z:.4f}\n" for v in verts)
        f.write("vt 0 0\n")
        f.writelines(f"vn {n.x:.3f} {n.y:.3f} {n.z:.3f}\n" for n in norms)
        for group, tris in faces.items():
            if tris:
                f.write(f"usemtl {group}\n")
                # the axis swap is a mirror, so the order is reversed to keep the faces outward
                f.writelines("f " + " ".join(f"{v}/1/{n}" for v, n in reversed(t)) + "\n" for t in tris)
    print(f"EXPORT {part}: {sum(map(len, faces.values()))} tris (from {total}), "
          f"min {tuple(round(c, 2) for c in lo)} max {tuple(round(c, 2) for c in hi)}")

for tag, part in (("Pivot_L", "pod_r"), ("Pivot_R", "pod_l")):
    print(f"EXPORT hinge {part}: {tuple(round(c, 2) for c in ue(bpy.data.objects[tag].matrix_world.translation))}")
