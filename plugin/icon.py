"""The gear menu picture: the Chimera from the front, pods down, as a white shape on nothing.

    blender -b chimera_nvg.blend --factory-startup -P plugin/icon.py -- <out.png>
"""
import sys

import bpy
from mathutils import Vector

root = bpy.data.objects["Chimera_Root"]
if root.animation_data:
    root.animation_data.action = None
root["deploy"] = 0.0
root.update_tag()
scene = bpy.context.scene
scene.frame_set(1)
keep = set(bpy.data.collections["Chimera"].all_objects)
for ob in scene.objects:
    ob.hide_render = ob not in keep
pts = [ob.matrix_world @ Vector(c) for ob in keep if ob.type == "MESH" for c in ob.bound_box]
lo, hi = Vector(map(min, zip(*pts))), Vector(map(max, zip(*pts)))

cam = bpy.data.cameras.new("icon")
cam.type = "ORTHO"
cam.ortho_scale = max(hi.x - lo.x, hi.z - lo.z) * 1.08
camera = bpy.data.objects.new("icon", cam)
scene.collection.objects.link(camera)
camera.location = ((lo.x + hi.x) / 2, lo.y - 50, (lo.z + hi.z) / 2)
camera.rotation_euler = (1.5707963, 0, 0)
scene.camera = camera
# Workbench with a flat light: shape and edges read at thumbnail size.
scene.render.engine = "BLENDER_WORKBENCH"
shade = scene.display.shading
shade.light, shade.color_type, shade.single_color = "STUDIO", "SINGLE", (1, 1, 1)
shade.show_cavity, shade.cavity_type = True, "BOTH"
scene.view_settings.view_transform = "Standard"
scene.render.film_transparent = True
scene.render.resolution_x = scene.render.resolution_y = 256
scene.render.resolution_percentage = 100
scene.render.image_settings.color_mode = "RGBA"
scene.render.filepath = sys.argv[sys.argv.index("--") + 1]
bpy.ops.render.render(write_still=True)
