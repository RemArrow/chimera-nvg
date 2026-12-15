"""Builds the Chimera quad-tube NVG. Run: blender -b -P build.py -- [--render] [views...]

Units: 1 Blender unit = 1 cm. -Y is the front (objective lenses), +Z is up.
The model is authored in the flat (side-by-side) pose; the "deploy" property on the
Chimera_Root empty swings each side up into the U pose (0 = flat, 1 = U).
"""
import math
import os
import shutil
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
PI = math.pi
FRONT = Vector((0, -1, 0))


# --------------------------------------------------------------------- materials
def principled(name, color, rough=0.5, metal=0.0, **extra):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = next(n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    b.inputs["Base Color"].default_value = (*color, 1)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Metallic"].default_value = metal
    for k, v in extra.items():
        b.inputs[k.replace("_", " ")].default_value = v
    m.diffuse_color = (*color, 1)
    return m


def add_grain(mat, scale, strength):
    nt = mat.node_tree
    bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    coord = nt.nodes.new("ShaderNodeTexCoord")
    noise = nt.nodes.new("ShaderNodeTexNoise")
    noise.inputs["Scale"].default_value = scale
    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = strength
    bump.inputs["Distance"].default_value = 0.05
    nt.links.new(coord.outputs["Object"], noise.inputs["Vector"])
    nt.links.new(noise.outputs["Fac"], bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])


def add_reflection(mat, spots):
    """Painted-on coating reflections: glow where the reflection vector nears a direction."""
    nt = mat.node_tree
    bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    coord = nt.nodes.new("ShaderNodeTexCoord")

    def node(kind, op, a, b):
        n = nt.nodes.new(kind)
        n.operation = op
        for i, v in enumerate((a, b)):
            if hasattr(v, "is_output"):
                nt.links.new(v, n.inputs[i])
            else:
                n.inputs[i].default_value = v
        return n.outputs["Value" if op == "DOT_PRODUCT" or kind == "ShaderNodeMath" else "Vector"]

    total = (0.0, 0.0, 0.0)
    for direction, lo, hi, color, gain in spots:
        dot = node("ShaderNodeVectorMath", "DOT_PRODUCT", coord.outputs["Reflection"],
                   Vector(direction).normalized())
        rng = nt.nodes.new("ShaderNodeMapRange")
        rng.interpolation_type = "SMOOTHSTEP"
        rng.inputs["From Min"].default_value = lo
        rng.inputs["From Max"].default_value = hi
        nt.links.new(dot, rng.inputs["Value"])
        tint = node("ShaderNodeVectorMath", "MULTIPLY", tuple(c * gain for c in color),
                    (1, 1, 1))
        scaled = nt.nodes.new("ShaderNodeVectorMath")
        scaled.operation = "SCALE"
        nt.links.new(tint, scaled.inputs[0])
        nt.links.new(rng.outputs["Result"], scaled.inputs["Scale"])
        total = node("ShaderNodeVectorMath", "ADD", total, scaled.outputs["Vector"])
    nt.links.new(total, bsdf.inputs["Emission Color"])
    bsdf.inputs["Emission Strength"].default_value = 1.0


def add_softboxes(mat, boxes):
    """Rectangular studio-light reflections painted onto a domed lens."""
    nt = mat.node_tree
    bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    coord = nt.nodes.new("ShaderNodeTexCoord")
    xyz = nt.nodes.new("ShaderNodeSeparateXYZ")
    nt.links.new(coord.outputs["Reflection"], xyz.inputs[0])

    def math_node(op, a, b):
        n = nt.nodes.new("ShaderNodeMath")
        n.operation = op
        for i, v in enumerate((a, b)):
            if hasattr(v, "is_output"):
                nt.links.new(v, n.inputs[i])
            else:
                n.inputs[i].default_value = v
        return n.outputs["Value"]

    def step(socket, edge):
        rng = nt.nodes.new("ShaderNodeMapRange")
        rng.interpolation_type = "SMOOTHSTEP"
        rng.inputs["From Min"].default_value = edge - 0.025
        rng.inputs["From Max"].default_value = edge + 0.025
        nt.links.new(socket, rng.inputs["Value"])
        return rng.outputs["Result"]

    total = 0.0
    for (x0, x1), (z0, z1), gain in boxes:
        mask = gain
        for socket, lo, hi in ((xyz.outputs["X"], x0, x1), (xyz.outputs["Z"], z0, z1)):
            mask = math_node("MULTIPLY", mask,
                             math_node("SUBTRACT", step(socket, lo), step(socket, hi)))
        total = math_node("ADD", total, mask)
    bsdf.inputs["Emission Color"].default_value = (0.86, 0.90, 0.95, 1)
    nt.links.new(total, bsdf.inputs["Emission Strength"])


def make_materials():
    M = {
        "tan": principled("FDE_Polymer", (0.285, 0.172, 0.078), 0.52),
        "tan_metal": principled("FDE_Anodized", (0.265, 0.162, 0.076), 0.40, 0.35),
        "black": principled("Black_Anodized", (0.036, 0.039, 0.044), 0.34, 0.6),
        "matte": principled("Black_Matte", (0.006, 0.006, 0.007), 0.65),
        "steel": principled("Screw_Steel", (0.20, 0.19, 0.18), 0.32, 1.0),
        "glass": principled("Lens_Coated", (0.010, 0.030, 0.17), 0.03, 0.85,
                            Coat_Weight=1.0, Coat_Roughness=0.02),
        # no lamp speculars: every highlight on the eyepieces comes from add_softboxes
        "glass_rear": principled("Lens_Eyepiece", (0.012, 0.015, 0.017), 0.015, 0.0,
                                 Specular_IOR_Level=0.0),
    }
    add_reflection(M["glass"], [
        ((0.0, -0.97, 0.24), 0.45, 0.88, (0.012, 0.10, 1.0), 0.65),    # broad blue coating
        ((0.0, -0.80, -0.60), 0.825, 0.900, (0.80, 0.76, 0.50), 0.65),  # warm lower reflection
        ((-0.52, -0.74, 0.42), 0.972, 0.990, (0.55, 0.80, 1.0), 0.8),  # small glint
    ])
    add_softboxes(M["glass_rear"], [
        # reflection-vector x range, z range, brightness (+x is screen-left from behind)
        ((0.42, 0.80), (-0.55, 0.62), 0.45),   # broad box, curves with the dome
        ((-0.20, -0.11), (-0.35, 0.70), 0.22),  # narrow strip
        ((-0.75, -0.45), (-0.70, -0.52), 0.12),  # low fill
    ])
    add_grain(M["tan"], 14.0, 0.18)
    add_grain(M["tan_metal"], 22.0, 0.10)
    return M


# ---------------------------------------------------------------------- geometry
def new_obj(name, bm, mat, coll, parent=None, smooth=True):
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(name, me)
    coll.objects.link(ob)
    me.materials.append(mat)
    if smooth:
        me.shade_auto_smooth() if hasattr(me, "shade_auto_smooth") else None
        for p in me.polygons:
            p.use_smooth = True
        me.set_sharp_from_angle(angle=math.radians(35))
    if parent:
        ob.parent = parent
        ob.matrix_parent_inverse = parent.matrix_world.inverted()
    return ob


def frame(origin, axis):
    """Matrix mapping local +Z onto axis, placed at origin."""
    q = Vector((0, 0, 1)).rotation_difference(Vector(axis).normalized())
    return Matrix.Translation(origin) @ q.to_matrix().to_4x4()


def lathe(bm, origin, axis, profile, seg=64, radial=None):
    """Surface of revolution. profile = [(dist_along_axis, radius), ...] closed by caps.

    radial(i_segment, profile_index) -> radius multiplier (for knurling).
    """
    mtx = frame(origin, axis)
    rings = []
    for j, (d, r) in enumerate(profile):
        ring = []
        for i in range(seg):
            a = 2 * PI * i / seg
            rr = r * (radial(i, j) if radial else 1.0)
            ring.append(bm.verts.new(mtx @ Vector((rr * math.cos(a), rr * math.sin(a), d))))
        rings.append(ring)
    for a, b in zip(rings, rings[1:]):
        for i in range(seg):
            k = (i + 1) % seg
            bm.faces.new((a[i], a[k], b[k], b[i]))
    bm.faces.new(rings[0][::-1])
    bm.faces.new(rings[-1])


def ring_solid(bm, origin, axis, profile, seg=96, radial=None):
    """Closed annular profile [(dist, radius), ...] revolved (a hollow ring)."""
    mtx = frame(origin, axis)
    rings = []
    for j, (d, r) in enumerate(profile):
        ring = []
        for i in range(seg):
            a = 2 * PI * i / seg
            rr = r * (radial(i, j) if radial else 1.0)
            ring.append(bm.verts.new(mtx @ Vector((rr * math.cos(a), rr * math.sin(a), d))))
        rings.append(ring)
    n = len(rings)
    for j in range(n):
        a, b = rings[j], rings[(j + 1) % n]
        for i in range(seg):
            k = (i + 1) % seg
            bm.faces.new((a[i], a[k], b[k], b[i]))


def box(bm, center, size, rot=None):
    mtx = Matrix.Translation(center)
    if rot:
        mtx = mtx @ rot
    mtx = mtx @ Matrix.Diagonal((*size, 1))
    bmesh.ops.create_cube(bm, size=1.0, matrix=mtx)


def prism(bm, pts_xz, y0, y1):
    """Extrude an X/Z polygon along Y."""
    a = [bm.verts.new((x, y0, z)) for x, z in pts_xz]
    b = [bm.verts.new((x, y1, z)) for x, z in pts_xz]
    n = len(a)
    for i in range(n):
        k = (i + 1) % n
        bm.faces.new((a[i], a[k], b[k], b[i]))
    bm.faces.new(a)
    bm.faces.new(b[::-1])


def skin(bm, loops):
    """Bridge equal-length vertex loops given as coordinate lists, with end caps."""
    rings = [[bm.verts.new(p) for p in loop] for loop in loops]
    for a, b in zip(rings, rings[1:]):
        for i in range(len(a)):
            k = (i + 1) % len(a)
            bm.faces.new((a[i], a[k], b[k], b[i]))
    return rings


def loft_oval(bm, cx, cz, sections, n=32):
    """Stadium cross-sections along Y: [(y, half_separation, radius), ...]."""
    loops = []
    for y, h, r in sections:
        loop = []
        for side, start in ((1, -PI / 2), (-1, PI / 2)):
            for i in range(n + 1):
                a = start + PI * i / n
                loop.append((cx + side * h + r * math.cos(a), y, cz + r * math.sin(a)))
        loops.append(loop)
    rings = skin(bm, loops)
    bm.faces.new(rings[0])
    bm.faces.new(rings[-1][::-1])


def fig8(cx, cz, y, d, r, n=48):
    """Outline of two overlapping circles (centres cx +/- d)."""
    t = PI - math.acos(d / r)
    pts = []
    for side, mid in ((1, 0.0), (-1, PI)):
        for i in range(n):
            a = mid - t + 2 * t * i / n
            pts.append((cx + side * d + r * math.cos(a), y, cz + r * math.sin(a)))
    return pts


def ring8(bm, cx, cz, d, outer, inner, y0, y1):
    rings = skin(bm, [fig8(cx, cz, y0, d, outer), fig8(cx, cz, y1, d, outer),
                      fig8(cx, cz, y1, d, inner), fig8(cx, cz, y0, d, inner)])
    for i in range(len(rings[0])):
        k = (i + 1) % len(rings[0])
        bm.faces.new((rings[3][i], rings[3][k], rings[0][k], rings[0][i]))


def half_lens(bm, centre, y, r, toward, gap, cut_r, sag, n=96):
    """Domed circular lens with a crescent bitten out by the neighbour that sits proud of it.

    toward = +-1, x direction of the neighbour; gap = centre spacing; cut_r = its rim radius.
    """
    x0, z0 = centre
    loops = []
    for f in [1 - k / 24 for k in range(24)]:
        loop = []
        for i in range(n):
            a = 2 * PI * i / n
            c = toward * math.cos(a)
            disc = cut_r ** 2 - gap ** 2 * (1 - c * c)
            rr = min(r, gap * c - math.sqrt(disc)) if c > 0 and disc > 0 else r
            px, pz = f * rr * math.cos(a), f * rr * math.sin(a)
            h = sag * max(0.0, 1 - (px * px + pz * pz) / (r * r))
            loop.append((x0 + px, y + h, z0 + pz))
        loops.append(loop)
    rings = skin(bm, loops)
    bm.faces.new(rings[-1])


def loft_eight(bm, cx, cz, sections, n=40):
    """Loft the outline of two overlapping circles. sections = [(y, half_spacing, radius)]."""
    rings = []
    for y, d, r in sections:
        cut = math.acos(min(d / r, 1.0))
        pts = []
        for side, start in ((1, -(PI - cut)), (-1, cut)):
            span = 2 * (PI - cut)
            for i in range(n):
                a = start + span * i / n
                pts.append((cx + side * d + r * math.cos(a), cz + r * math.sin(a)))
        rings.append([bm.verts.new((x, y, z)) for x, z in pts])
    for a, b in zip(rings, rings[1:]):
        for i in range(len(a)):
            k = (i + 1) % len(a)
            bm.faces.new((a[i], a[k], b[k], b[i]))
    bm.faces.new(rings[0][::-1])
    bm.faces.new(rings[-1])


def bevel(ob, width, seg=3):
    mod = ob.modifiers.new("Bevel", "BEVEL")
    mod.width = width
    mod.segments = seg
    mod.limit_method = "ANGLE"
    mod.angle_limit = math.radians(35)
    mod.harden_normals = False
    return ob


def apply_all(ob):
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(ob.evaluated_get(dg))
    old = ob.data
    ob.modifiers.clear()
    ob.data = me
    bpy.data.meshes.remove(old)


def fuse(ob, voxel, ratio):
    """Voxel-merge overlapping solids into one moulded-looking shell."""
    r = ob.modifiers.new("Remesh", "REMESH")
    r.mode = "VOXEL"
    r.voxel_size = voxel
    s = ob.modifiers.new("Smooth", "SMOOTH")
    s.iterations = 6
    s.factor = 0.55
    d = ob.modifiers.new("Decimate", "DECIMATE")
    d.ratio = ratio
    apply_all(ob)
    for p in ob.data.polygons:
        p.use_smooth = True
    ob.data.set_sharp_from_angle(angle=math.radians(50))


def cut(ob, cutter_bm, coll):
    me = bpy.data.meshes.new("cutter")
    bmesh.ops.recalc_face_normals(cutter_bm, faces=cutter_bm.faces)
    cutter_bm.to_mesh(me)
    cutter_bm.free()
    c = bpy.data.objects.new("cutter", me)
    coll.objects.link(c)
    mod = ob.modifiers.new("Cut", "BOOLEAN")
    mod.object = c
    mod.operation = "DIFFERENCE"
    mod.solver = "EXACT"
    mod.use_self = True
    apply_all(ob)
    bpy.data.objects.remove(c)
    bpy.data.meshes.remove(me)


# ------------------------------------------------------------------------- parts
def screw(M, coll, parent, pos, axis, r=0.24, name="Screw"):
    axis = Vector(axis).normalized()
    pos = Vector(pos)
    bm = bmesh.new()
    lathe(bm, pos, axis, [(-0.25, r), (0.10, r), (0.16, r * 0.78)], seg=20)
    bevel(new_obj(name, bm, M["steel"], coll, parent), 0.025, 2)
    bm = bmesh.new()
    lathe(bm, pos + axis * 0.12, axis, [(0, r * 0.45), (0.055, r * 0.45)], seg=6)
    new_obj(name + "_Socket", bm, M["matte"], coll, parent, smooth=False)


def objective(M, coll, parent, front, axis, tag):
    """Objective assembly. `front` = centre of the front face, `axis` points rearward."""
    front, axis = Vector(front), Vector(axis).normalized()
    at = lambda d: front + axis * d

    # Knurled grip ring: broad scallops on the rear band, fine thread on the lip.
    def knurl(i, j):
        return 0.945 if j in (6, 7) and i % 8 in (0, 1) else 1.0

    bm = bmesh.new()
    ring_solid(bm, front, axis, [
        (0.00, 1.50), (0.00, 1.68), (0.06, 1.76), (0.62, 1.76), (0.70, 1.68),
        (0.78, 1.90), (0.86, 1.93), (1.62, 1.93), (1.70, 1.82), (1.90, 1.70),
        (1.90, 1.30), (0.55, 1.30), (0.45, 1.46), (0.10, 1.50)], seg=192, radial=knurl)
    bevel(new_obj(f"Objective_Ring_{tag}", bm, M["black"], coll, parent), 0.025, 2)

    for n in range(5):  # thread lines on the lip
        bm = bmesh.new()
        d = 0.12 + n * 0.11
        ring_solid(bm, front, axis, [(d, 1.755), (d + 0.03, 1.79), (d + 0.06, 1.755)], seg=96)
        new_obj(f"Objective_Thread_{tag}", bm, M["black"], coll, parent)

    side0 = axis.cross(Vector((0, 0, 1))).normalized()
    up0 = side0.cross(axis).normalized()
    for a in (20, 140, 260):  # spanner holes in the front face
        rad = side0 * math.cos(math.radians(a)) + up0 * math.sin(math.radians(a))
        bm = bmesh.new()
        lathe(bm, at(-0.012) + rad * 1.59, axis, [(0, 0.065), (0.05, 0.065)], seg=12)
        new_obj(f"Ring_Hole_{tag}", bm, M["matte"], coll, parent)

    bm = bmesh.new()  # domed coated glass
    dome = [(2.2 - math.sqrt(2.2 ** 2 - r ** 2), r)
            for r in (0.08, 0.3, 0.55, 0.8, 1.0, 1.18, 1.34)]
    lathe(bm, at(0.16), axis, dome + [(0.62, 1.34)], seg=64)
    new_obj(f"Objective_Lens_{tag}", bm, M["glass"], coll, parent)

    bm = bmesh.new()  # dark retaining ring around the glass
    ring_solid(bm, front, axis, [(0.30, 1.22), (0.34, 1.32), (0.62, 1.34), (0.62, 1.22)], seg=64)
    new_obj(f"Lens_Retainer_{tag}", bm, M["matte"], coll, parent)

    bm = bmesh.new()  # inner spacer ring, tan collar
    lathe(bm, at(1.86), axis, [(0, 1.66), (0.06, 1.72), (0.30, 1.72), (0.36, 1.66)])
    bevel(new_obj(f"Objective_Spacer_{tag}", bm, M["matte"], coll, parent), 0.02, 2)

    bm = bmesh.new()
    lathe(bm, at(2.16), axis, [(0, 1.90), (0.08, 2.02), (0.72, 2.02), (0.86, 1.86)])
    bevel(new_obj(f"Collar_{tag}", bm, M["tan"], coll, parent), 0.05)

    # Screw ears on the collar, at the diagonals that don't collide with the other tube.
    side = axis.cross(Vector((0, 0, 1))).normalized()
    up = side.cross(axis).normalized()
    for a in (45, 135, 225, 315):
        rad = side * math.cos(math.radians(a)) + up * math.sin(math.radians(a))
        c = at(2.55) + rad * 2.02
        bm = bmesh.new()
        lathe(bm, c - axis * 0.36, axis, [(0, 0.36), (0.72, 0.36)], seg=24)
        bevel(new_obj(f"Ear_{tag}", bm, M["tan"], coll, parent), 0.08)
        screw(M, coll, parent, c - axis * 0.36, -axis, 0.22)


def pod(M, coll, parent, s):
    """One monocular pair. s = -1 left, +1 right."""
    tag = "L" if s < 0 else "R"
    Z = -4.4
    yaw = math.radians(30)
    in_front = Vector((s * 3.30, -6.3, Z))
    in_axis = Vector((0, 1, 0))
    out_front = Vector((s * 8.55, -5.2, Z))
    out_axis = Vector((-s * math.sin(yaw), math.cos(yaw), 0))
    cx = s * 3.5  # rear barrel, just outboard of the inner tube

    objective(M, coll, parent, in_front, in_axis, tag + "_in")
    objective(M, coll, parent, out_front, out_axis, tag + "_out")

    bm = bmesh.new()
    # barrels
    for front, axis, length in ((in_front, in_axis, 7.4), (out_front, out_axis, 6.9)):
        lathe(bm, front + axis * 2.7, axis,
              [(0, 1.78), (length - 2.7 - 0.4, 1.80), (length - 2.7, 1.55)])
        for d in (3.35,):  # moulded rib
            lathe(bm, front + axis * d, axis,
                  [(0, 1.80), (0.07, 1.93), (0.33, 1.93), (0.40, 1.80)])
        # strap along the top of each barrel
        side = axis.cross(Vector((0, 0, 1))).normalized()
        q = Vector((0, 1, 0)).rotation_difference(axis).to_matrix().to_4x4()
        for off in (Vector((0, 0, 1.72)), Vector((0, 0, -1.72))):
            box(bm, front + axis * 4.3 + off, (0.55, 2.8, 0.34), q)
    # rear housing: waisted figure-8 that hugs the two eyepieces
    loft_eight(bm, cx, Z, [(-0.6, 0.45, 1.50), (0.5, 0.75, 1.80), (1.6, 1.00, 1.86),
                           (2.8, 1.14, 1.82), (4.3, 1.14, 1.80), (4.4, 1.14, 1.98),
                           (4.8, 1.14, 1.98), (4.9, 1.14, 1.80), (5.3, 1.14, 1.74)])
    box(bm, (cx, 2.1, Z), (2.6, 3.6, 3.0))
    for dz in (-2.02, 2.02):  # screw bosses on the flange
        lathe(bm, (cx + s * 0.9, 4.2, Z + dz), (0, 1, 0), [(0, 0.34), (0.66, 0.34)], seg=20)
    # moulded panel lines on the rear-facing side of the outer barrel
    normal = Vector((s * math.cos(yaw), math.sin(yaw), 0))
    q = Vector((0, 1, 0)).rotation_difference(out_axis).to_matrix().to_4x4()
    for ang in (-38, 0, 38):
        rad = normal * math.cos(math.radians(ang)) + Vector((0, 0, math.sin(math.radians(ang))))
        box(bm, out_front + out_axis * 4.5 + rad * 1.78, (0.22, 2.4, 0.22), q)
    lathe(bm, out_front + out_axis * 5.0, out_axis,
          [(0, 1.80), (0.07, 1.95), (0.30, 1.95), (0.37, 1.80)])
    # front bridge of material between the two barrels
    box(bm, (s * 5.2, -0.7, Z), (3.4, 2.6, 2.5))
    # boss that takes the neck of the arm
    box(bm, (s * 3.9, 2.0, Z + 2.15), (2.4, 2.8, 0.9))
    # flat outer face (faces sideways once deployed)
    box(bm, (cx, 2.1, Z - 1.70), (3.6, 4.6, 0.60))
    body = new_obj(f"Pod_Body_{tag}", bm, M["tan"], coll, parent)
    fuse(body, 0.055, 0.22)

    # eyepieces: one shared figure-8 rim; the inner dome sits proud and bites into the outer
    d, r, sag = 1.14, 1.54, 0.72
    x_in, x_out = cx - s * d, cx + s * d
    bm = bmesh.new()
    ring8(bm, cx, Z, d, r + 0.17, r + 0.01, 5.0, 5.62)
    bevel(new_obj(f"Eyepiece_Rim_{tag}", bm, M["tan"], coll, parent), 0.035, 2)
    bm = bmesh.new()  # black seat behind the glass
    ring8(bm, cx, Z, d, r + 0.02, r - 0.09, 5.0, 5.46)
    new_obj(f"Eyepiece_Liner_{tag}", bm, M["matte"], coll, parent)
    bm = bmesh.new()  # thin black lip round the proud lens
    ring_solid(bm, (x_in, 5.0, Z), (0, 1, 0),
               [(0, r - 0.07), (0, r + 0.01), (0.78, r + 0.01), (0.82, r - 0.03),
                (0.78, r - 0.07)], seg=96)
    new_obj(f"Eyepiece_Lip_{tag}", bm, M["matte"], coll, parent)
    bm = bmesh.new()
    dome = [(sag * (1 - (k / 24) ** 2), (r - 0.05) * k / 24) for k in range(23, 0, -1)]
    lathe(bm, (x_in, 5.74, Z), (0, 1, 0), [(-0.3, r - 0.05), (0, r - 0.05)] + dome, seg=96)
    new_obj(f"Eyepiece_Lens_{tag}_in", bm, M["glass_rear"], coll, parent)
    bm = bmesh.new()
    half_lens(bm, (x_out, Z), 5.42, r - 0.05, -s, 2 * d, r + 0.03, sag, n=192)
    new_obj(f"Eyepiece_Lens_{tag}_out", bm, M["glass_rear"], coll, parent)

    # embossed frames on the outer face
    fz = Z - 2.04
    bm = bmesh.new()
    for y0, y1 in ((0.15, 1.85), (2.35, 4.15)):
        for y in (y0, y1):
            box(bm, (cx, y, fz), (3.5, 0.22, 0.2))
        for dx in (-1.64, 1.64):
            box(bm, (cx + dx, (y0 + y1) / 2, fz), (0.22, y1 - y0 + 0.22, 0.2))
    for dx in (-0.9, 0.9):
        box(bm, (cx + dx, -0.7, fz + 0.12), (0.22, 1.5, 0.2),
            Matrix.Rotation(math.radians(dx * s * 25), 4, "Z"))
    bevel(new_obj(f"Panel_Frame_{tag}", bm, M["tan"], coll, parent, smooth=False), 0.07, 3)

    # rear screws and side button
    for side in (-1, 1):  # countersunk on the face of the figure-8 rim
        for a in (math.radians(42), math.radians(-42)):
            screw(M, coll, parent, (cx + side * (1.14 + 1.63 * math.cos(a)), 5.57,
                                    Z + 1.63 * math.sin(a)), (0, 1, 0), 0.11)
    bm = bmesh.new()
    lathe(bm, (cx, 2.1, Z - 1.92), (0, 0, -1),
          [(0, 0.55), (0.28, 0.55), (0.34, 0.40), (0.55, 0.40), (0.62, 0.30)], seg=32)
    bevel(new_obj(f"Side_Button_{tag}", bm, M["black"], coll, parent), 0.03, 2)

    # --- arm (flat pose: bar above the pod, drooping slightly from the hinge)
    before_arm = set(coll.objects)
    bm = bmesh.new()
    prism(bm, [(s * 2.15, -0.75), (s * 3.6, -0.62), (s * 6.3, -0.55),
               (s * 6.3, 0.55), (s * 4.8, 0.60), (s * 2.15, 0.85)], 1.25, 2.75)
    # neck down to the pod
    prism(bm, [(s * 3.0, -0.55), (s * 5.1, -0.55), (s * 4.8, -2.55), (s * 3.3, -2.55)], 1.0, 3.0)
    arm = new_obj(f"Arm_{tag}", bm, M["tan_metal"], coll, parent, smooth=False)
    bevel(arm, 0.16)

    bm = bmesh.new()  # raised spine on the front face
    box(bm, (s * 4.3, 1.19, -0.02), (2.8, 0.16, 0.42))
    bevel(new_obj(f"Arm_Rib_{tag}", bm, M["tan_metal"], coll, parent, smooth=False), 0.05, 2)
    for x in (3.3, 5.6):
        screw(M, coll, parent, (s * x, 1.22, -0.02), FRONT, 0.27)
        screw(M, coll, parent, (s * x, 2.78, -0.05), (0, 1, 0), 0.20)

    # angled tube on the rear face, from the hinge out along the arm
    a, b = Vector((s * 2.3, 3.22, 0.28)), Vector((s * 4.9, 2.95, -0.22))
    run = (b - a).length
    bm = bmesh.new()
    lathe(bm, a, b - a, [(0, 0.34), (run, 0.34)], seg=28)
    lathe(bm, a, b - a, [(0.45, 0.43), (0.72, 0.43)], seg=28)
    lathe(bm, a, b - a, [(run - 0.55, 0.45), (run, 0.45), (run + 0.1, 0.32)], seg=28)
    bevel(new_obj(f"Arm_Tube_{tag}", bm, M["tan_metal"], coll, parent), 0.04, 2)

    # adjuster knob on the end of the arm
    bm = bmesh.new()
    lathe(bm, (s * 6.2, 2.0, -0.02), (s, 0, 0), [(0, 0.66), (0.35, 0.66), (0.45, 0.55)], seg=32)
    bevel(new_obj(f"Knob_Base_{tag}", bm, M["tan_metal"], coll, parent), 0.04)

    def teeth(i, j):
        return 0.90 if i % 4 < 2 and j in (1, 2, 4, 5) else 1.0

    bm = bmesh.new()
    lathe(bm, (s * 6.6, 2.0, -0.02), (s, 0, 0),
          [(0, 0.60), (0.08, 0.86), (0.50, 0.86), (0.60, 0.70), (0.70, 0.86),
           (1.12, 0.86), (1.20, 0.60)], seg=96, radial=teeth)
    bevel(new_obj(f"Knob_{tag}", bm, M["black"], coll, parent), 0.02, 2)

    hinge = Matrix.Translation((s * 2.15, 2.0, 0.0))
    droop = hinge @ Matrix.Rotation(s * math.radians(14), 4, "Y") @ hinge.inverted()
    for ob in set(coll.objects) - before_arm:
        ob.data.transform(droop)


def bridge(M, coll, parent):
    bm = bmesh.new()  # main centre block
    prism(bm, [(-1.75, -0.95), (-0.9, -1.45), (0.9, -1.45), (1.75, -0.95),
               (1.75, 0.95), (1.1, 1.35), (-1.1, 1.35), (-1.75, 0.95)], 0.7, 3.0)
    bevel(new_obj("Bridge_Block", bm, M["tan_metal"], coll, parent, smooth=False), 0.22)

    for s in (-1, 1):
        bm = bmesh.new()  # hinge knuckles
        lathe(bm, (s * 2.15, 0.85, 0.0), (0, 1, 0),
              [(0, 0.80), (0.12, 0.95), (2.18, 0.95), (2.30, 0.80)], seg=48)
        bevel(new_obj("Hinge", bm, M["tan_metal"], coll, parent), 0.06)
        screw(M, coll, parent, (s * 2.15, 0.82, 0.0), FRONT, 0.46, "Hinge_Screw")
        bm = bmesh.new()
        box(bm, (s * 1.65, 1.85, 0.0), (1.1, 1.7, 1.1))
        bevel(new_obj("Hinge_Web", bm, M["tan_metal"], coll, parent, smooth=False), 0.12)

    # round front sensor / IR cap with mesh face
    bm = bmesh.new()
    lathe(bm, (0, 0.8, -0.05), FRONT,
          [(0, 1.30), (0.9, 1.30), (1.0, 1.42), (1.55, 1.42), (1.62, 1.34)])
    bevel(new_obj("Cap_Housing", bm, M["tan_metal"], coll, parent), 0.06)
    bm = bmesh.new()
    ring_solid(bm, (0, -0.80, -0.05), FRONT,
               [(0, 1.00), (0, 1.30), (0.20, 1.24), (0.20, 1.00)], seg=64)
    bevel(new_obj("Cap_Bezel", bm, M["tan_metal"], coll, parent), 0.03, 2)
    bm = bmesh.new()
    lathe(bm, (0, -0.80, -0.05), FRONT, [(0, 1.02), (0.03, 1.02)])
    new_obj("Cap_Backing", bm, M["matte"], coll, parent)
    bm = bmesh.new()  # honeycomb dots
    step = 0.17
    for row in range(-7, 8):
        for col in range(-7, 8):
            x = col * step + (row % 2) * step / 2
            z = row * step * 0.866
            if math.hypot(x, z) < 0.94:
                lathe(bm, (x, -0.82, z - 0.05), FRONT, [(0, 0.062), (0.05, 0.045)], seg=6)
    new_obj("Cap_Mesh", bm, M["black"], coll, parent, smooth=False)

    # helmet mount shoe on top
    bm = bmesh.new()  # round mount post
    lathe(bm, (0, 2.0, 1.15), (0, 0, 1),
          [(0, 0.92), (0.22, 0.92), (0.28, 0.74), (0.50, 0.74), (0.55, 0.82), (0.95, 0.82)])
    bevel(new_obj("Mount_Post", bm, M["tan_metal"], coll, parent), 0.04, 2)
    bm = bmesh.new()
    prism(bm, [(-0.95, 1.98), (0.95, 1.98), (1.35, 2.42), (-1.35, 2.42)], 0.7, 3.3)
    for s in (-1, 1):
        box(bm, (s * 0.95, 2.0, 2.55), (0.45, 2.6, 0.30))
    box(bm, (0, 3.0, 2.55), (1.5, 0.45, 0.30))
    bevel(new_obj("Mount_Shoe", bm, M["black"], coll, parent, smooth=False), 0.07, 2)
    bm = bmesh.new()
    box(bm, (0, 0.95, 2.55), (0.55, 0.55, 0.34))
    bevel(new_obj("Mount_Catch", bm, M["black"], coll, parent, smooth=False), 0.08, 2)

    # lever, latch posts
    bm = bmesh.new()
    box(bm, (-1.55, 0.95, 1.55), (1.15, 0.35, 0.28), Matrix.Rotation(math.radians(18), 4, "Y"))
    bevel(new_obj("Lever", bm, M["black"], coll, parent, smooth=False), 0.08, 2)
    screw(M, coll, parent, (-1.05, 0.75, 1.32), FRONT, 0.22)
    screw(M, coll, parent, (1.20, 0.70, 0.75), FRONT, 0.24)

    # bottom nub
    bm = bmesh.new()
    box(bm, (0, 1.6, -1.75), (1.35, 1.5, 0.95))
    bevel(new_obj("Bottom_Nub", bm, M["tan_metal"], coll, parent, smooth=False), 0.3, 4)
    screw(M, coll, parent, (0, 0.83, -1.75), FRONT, 0.34)

    rear = (0, 1, 0)
    for s in (-1, 1):
        # hinge end caps
        bm = bmesh.new()
        ring_solid(bm, (s * 2.15, 3.12, 0.0), rear,
                   [(0, 0.42), (0, 0.74), (0.14, 0.70), (0.14, 0.46)], seg=48)
        bevel(new_obj("Hinge_Cap", bm, M["tan_metal"], coll, parent), 0.03, 2)
        screw(M, coll, parent, (s * 2.15, 3.18, 0.0), rear, 0.36, "Hinge_Screw_Rear")
        # fasteners beside the centre rail
        screw(M, coll, parent, (s * 0.85, 3.08, 0.12), rear, 0.34, "Rail_Screw")
        bm = bmesh.new()
        ring_solid(bm, (s * 0.85, 3.0, 0.12), rear,
                   [(0, 0.36), (0, 0.50), (0.14, 0.50), (0.14, 0.36)], seg=40)
        new_obj("Rail_Washer", bm, M["black"], coll, parent)
        bm = bmesh.new()  # dark face ring on the hinge
        ring_solid(bm, (s * 2.15, 3.24, 0.0), rear,
                   [(0, 0.50), (0, 0.64), (0.07, 0.64), (0.07, 0.50)], seg=48)
        new_obj("Hinge_Ring", bm, M["black"], coll, parent)
        bm = bmesh.new()  # lanyard loop
        ring_solid(bm, (s * 1.55, 2.5, 1.45), rear,
                   [(0, 0.22), (0, 0.38), (0.22, 0.38), (0.22, 0.22)], seg=32)
        bevel(new_obj("Loop", bm, M["tan_metal"], coll, parent), 0.04, 2)
    bm = bmesh.new()  # centre rail
    box(bm, (0, 3.14, 0.20), (0.74, 0.36, 1.85))
    box(bm, (0.30, 3.22, 0.75), (0.34, 0.30, 0.55))
    bevel(new_obj("Rear_Rail", bm, M["steel"], coll, parent, smooth=False), 0.05, 2)
    for x, z in ((-0.08, 0.72), (0.05, 0.05), (-0.08, -0.45)):
        bm = bmesh.new()
        box(bm, (x, 3.34, z), (0.26, 0.06, 0.28))
        new_obj("Rail_Slot", bm, M["matte"], coll, parent, smooth=False)
    bm = bmesh.new()  # bottom eye
    ring_solid(bm, (0, 2.35, -1.80), rear,
               [(0, 0.24), (0, 0.62), (0.55, 0.62), (0.62, 0.54), (0.62, 0.24)], seg=40)
    bevel(new_obj("Bottom_Eye", bm, M["tan_metal"], coll, parent), 0.04, 2)
    screw(M, coll, parent, (0, 2.72, -1.80), rear, 0.28)

    # retention cord
    def cord(name, pts, radius, mat):
        cu = bpy.data.curves.new(name, "CURVE")
        cu.dimensions = "3D"
        cu.bevel_depth = radius
        cu.bevel_resolution = 4
        cu.use_fill_caps = True
        sp = cu.splines.new("BEZIER")
        sp.bezier_points.add(len(pts) - 1)
        for p, co in zip(sp.bezier_points, pts):
            p.co = co
            p.handle_left_type = p.handle_right_type = "AUTO"
        cu.materials.append(mat)
        ob = bpy.data.objects.new(name, cu)
        coll.objects.link(ob)
        ob.parent = parent

    cord("Cord", [(-1.6, 0.9, 1.0), (-2.3, 0.2, 1.55), (-2.9, 0.4, 0.95), (-2.3, 0.9, 0.7)],
         0.07, M["matte"])


# ------------------------------------------------------------------ scene set-up
def empty(name, loc, coll, parent=None):
    e = bpy.data.objects.new(name, None)
    e.empty_display_size = 1.0
    e.location = loc
    coll.objects.link(e)
    if parent:
        e.parent = parent
    return e


def studio(scene, coll):
    world = bpy.data.worlds.new("Studio")
    scene.world = world
    world.use_nodes = True
    nt = world.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputWorld")
    lp = nt.nodes.new("ShaderNodeLightPath")
    mix = nt.nodes.new("ShaderNodeMixShader")
    soft = nt.nodes.new("ShaderNodeBackground")
    soft.inputs["Color"].default_value = (0.8, 0.82, 0.85, 1)
    soft.inputs["Strength"].default_value = 0.45
    white = nt.nodes.new("ShaderNodeBackground")
    white.inputs["Color"].default_value = (1, 1, 1, 1)
    white.inputs["Strength"].default_value = 1.15
    nt.links.new(lp.outputs["Is Camera Ray"], mix.inputs["Fac"])
    nt.links.new(soft.outputs[0], mix.inputs[1])
    nt.links.new(white.outputs[0], mix.inputs[2])
    nt.links.new(mix.outputs[0], out.inputs["Surface"])

    for name, loc, energy, size in (
            ("Key", (-28, -34, 30), 14000, 18),
            ("Fill", (36, -20, 6), 5000, 26),
            ("Rim", (8, 32, 28), 9000, 14),
            ("Under", (0, -18, -28), 2200, 20)):
        li = bpy.data.lights.new(name, "AREA")
        li.energy = energy
        li.shape = "DISK"
        li.size = size
        ob = bpy.data.objects.new(name, li)
        ob.location = loc
        ob.rotation_euler = (-Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        coll.objects.link(ob)


# name: (direction from target towards the camera, deploy value)
VIEWS = {
    "hero": ((0.02, -1.0, 0.42), 1.0),
    "flat": ((0.0, -1.0, 0.04), 0.0),
    "rear": ((0.0, 1.0, 0.06), 1.0),
    "side": ((0.78, -0.72, 0.30), 1.0),
    "rear_flat": ((0.0, 1.0, 0.12), 0.0),
}


def add_camera(scene, coll, name, direction, deploy, root, also=()):
    cam = bpy.data.cameras.new(name)
    cam.lens = 135
    ob = bpy.data.objects.new("Cam_" + name, cam)
    coll.objects.link(ob)
    pts = []
    for value in (*also, deploy):
        root["deploy"] = value
        root.update_tag()
        bpy.context.view_layer.update()
        dg = bpy.context.evaluated_depsgraph_get()
        for o in bpy.data.collections["Chimera"].all_objects:
            if o.type in {"MESH", "CURVE"}:
                ev = o.evaluated_get(dg)
                pts += [ev.matrix_world @ Vector(c) for c in ev.bound_box]
    lo = Vector(map(min, zip(*pts)))
    hi = Vector(map(max, zip(*pts)))
    target = (lo + hi) / 2
    d = Vector(direction).normalized()
    ob.rotation_euler = d.to_track_quat("Z", "Y").to_euler()
    ob.location = target + d * 100
    scene.camera = ob
    bpy.context.view_layer.update()
    flat = [c for p in pts for c in p]
    loc, _ = ob.camera_fit_coords(dg, flat)
    ob.location = loc + d * 9  # breathing room
    return ob


# fold animation: hold in the U shape, swing down to side by side, hold
FOLD_KEYS = ((1, 1.0), (12, 1.0), (48, 0.0), (60, 0.0))


def animate(scene, root):
    scene.render.fps = 24
    scene.frame_start, scene.frame_end = FOLD_KEYS[0][0], FOLD_KEYS[-1][0]
    for frame_no, value in FOLD_KEYS:
        root["deploy"] = value
        root.keyframe_insert('["deploy"]', frame=frame_no)
    scene.frame_set(scene.frame_start)


def render_fold(scene, cam, folder):
    """PNG frames of the fold; frames inside a hold are copied, not re-rendered."""
    os.makedirs(folder, exist_ok=True)
    scene.camera = cam
    scene.cycles.samples = 24
    scene.render.resolution_percentage = 60
    last_pose, last_path = None, None
    for f in range(scene.frame_start, scene.frame_end + 1):
        scene.frame_set(f)
        pose = round(bpy.data.objects["Chimera_Root"]["deploy"], 4)
        path = os.path.join(folder, f"{f:03d}.png")
        if pose == last_pose:
            shutil.copyfile(last_path, path)
        else:
            scene.render.filepath = path
            bpy.ops.render.render(write_still=True)
        last_pose, last_path = pose, path


def build():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.unit_settings.system = "METRIC"
    scene.unit_settings.scale_length = 0.01
    scene.unit_settings.length_unit = "CENTIMETERS"

    coll = bpy.data.collections.new("Chimera")
    stage = bpy.data.collections.new("Studio")
    scene.collection.children.link(coll)
    scene.collection.children.link(stage)

    M = make_materials()
    root = empty("Chimera_Root", (0, 0, 0), coll)
    root["deploy"] = 0.0
    root.id_properties_ui("deploy").update(
        min=0.0, max=1.0, description="0 = pods side by side, 1 = U shape")
    pivots = {}
    for s, tag in ((-1, "L"), (1, "R")):
        pivots[s] = empty(f"Pivot_{tag}", (s * 2.15, 2.0, 0.0), coll, root)
    bpy.context.view_layer.update()

    bridge(M, coll, root)
    for s in (-1, 1):
        pod(M, coll, pivots[s], s)

    for s in (-1, 1):
        fc = pivots[s].driver_add("rotation_euler", 1)
        drv = fc.driver
        v = drv.variables.new()
        v.name = "d"
        v.targets[0].id = root
        v.targets[0].data_path = '["deploy"]'
        drv.expression = f"{-s * PI / 2:.6f} * d"

    studio(scene, stage)
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 96
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 1600
    scene.render.resolution_y = 1100
    bpy.context.preferences.filepaths.save_version = 0  # no .blend1 backups
    scene.view_settings.view_transform = "Standard"
    scene.view_settings.exposure = -0.1

    cams = {n: add_camera(scene, stage, n, d, dep, root) for n, (d, dep) in VIEWS.items()}
    cams["fold"] = add_camera(scene, stage, "fold", (0.0, -1.0, 0.22), 0.0, root, also=(0.5, 1.0))
    scene.camera = cams["hero"]
    animate(scene, root)
    return scene, root, cams


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    scene, root, cams = build()
    blend = os.path.join(HERE, "chimera_nvg.blend")
    bpy.ops.wm.save_as_mainfile(filepath=blend)
    print("saved", blend)
    if "--fold" in argv:
        render_fold(scene, cams["fold"], argv[argv.index("--fold") + 1])
        return
    if "--render" not in argv:
        return
    wanted = [a for a in argv if a in VIEWS] or list(VIEWS)
    if "--draft" in argv:
        scene.cycles.samples = 24
        scene.render.resolution_percentage = 55
    for name in wanted:
        scene.camera = cams[name]
        if root.animation_data:
            root.animation_data.action = None  # stills pick their own pose
        root["deploy"] = VIEWS[name][1]
        root.update_tag()
        scene.frame_set(scene.frame_current)
        scene.render.filepath = os.path.join(HERE, "renders", name + ".png")
        bpy.ops.render.render(write_still=True)


main()
