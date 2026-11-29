# Bakes the voxel example's two maps from terrain.blend:
#
#     blender -b examples/voxel/terrain/terrain.blend -P examples/voxel/terrain/bake.py
#     ... -P bake.py -- [--size N] [--samples N] [--out DIR] [--only height|color|preview]
#
# terrain.blend is the source: the landscape is made and changed there, by
# hand, in Blender (5.1). This script only reads it. It sets what a bake
# needs (the camera, the size, the samples, the color transform) in memory
# and never saves the file, so nothing done to the scene by hand is lost and
# nothing here needs keeping in step with it, beyond these names:
#   - "Bake Camera": orthographic, straight down on the middle 1,024 x 1,024
#     units of the landscape, a unit a cell of the game's map
#   - "Height Bake": a material that shows the ground's height as light, 0
#     to 1 for the game's heights 0 to 255. It is put on everything for the
#     height's render, in place of the "Terrain" material, whose displacement
#     is that same height (both take it from the "Terrain Height" node
#     group), 85 units for 1: three of the game's heights to a cell, which is
#     the relief the game draws with (view.c's SCALE)
#   - "Preview Camera": a look across the landscape, for --only preview
#
# What the scene is, for whoever changes it: "Terrain" is a square bigger
# than the map by a margin on every side, subdivided by a modifier (2,048
# quads a side when rendering) and displaced by its material. The margin is
# the same landscape again, there to cast its shadows and bounce its light
# into the map. The landscape repeats every 1,024 units without a seam
# because all of its noise is sampled on a torus in four dimensions (x
# around one circle, y around another: the "Torus" node of "Terrain Height"),
# and the game's world wraps around the same way. Keep that, and keep the
# sea flat at height 12 (TERRAIN_SEA in voxel.h), and anything else can
# change: the shapes, the colors, the sun, the sky.
#
# What it writes, beside this file unless --out says otherwise:
#   height.png  the ground's height, a pixel a cell, 16-bit gray: 0 to 65535
#               is the game's 0 to 255 (the height's fraction is kept, the
#               build rounds it)
#   color.png   the ground seen from straight above, a pixel a cell, with the
#               scene's light in it: sun, shadows, the sky's light in the
#               hollows. The game draws these colors as they are and does no
#               lighting of its own
#   preview.png a look across the landscape (--only preview; not used by the
#               build)
# The height is saved as it is (the Raw view transform); the color goes
# through the Standard transform. The pixel filter is a box a pixel wide, so
# a cell's color comes from that cell alone.
#
# The two maps are committed: building the game needs Python, not Blender
# (tools/make-voxel-terrain.py turns them into the ROM's data). After
# changing terrain.blend, bake again and commit the maps with it. --size
# renders them smaller, to try a change quickly (with --out, so as not to
# replace the real ones).

import argparse
import os
import sys

import bpy


def render(scene, path):
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    print("bake: wrote", path)


def main():
    parser = argparse.ArgumentParser(prog="bake.py")
    parser.add_argument("--size", type=int, default=1024)
    parser.add_argument("--samples", type=int, default=256)
    parser.add_argument("--out", default=os.path.dirname(os.path.abspath(__file__)))
    parser.add_argument("--only", choices=["height", "color", "preview"])
    argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    args = parser.parse_args(argv)

    scene = bpy.context.scene
    layer = bpy.context.view_layer
    scene.render.engine = "CYCLES"
    scene.cycles.device = "GPU"
    scene.render.use_file_extension = True
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.compression = 90
    scene.view_settings.look = "None"
    scene.view_settings.exposure = 0.0
    scene.view_settings.gamma = 1.0

    if args.only == "preview":
        scene.camera = bpy.data.objects["Preview Camera"]
        scene.render.resolution_x = 960
        scene.render.resolution_y = 640
        scene.cycles.samples = min(args.samples, 64)
        scene.cycles.use_denoising = True
        scene.view_settings.view_transform = "Standard"
        scene.render.image_settings.color_mode = "RGB"
        scene.render.image_settings.color_depth = "8"
        render(scene, os.path.join(args.out, "preview.png"))
        return

    scene.camera = bpy.data.objects["Bake Camera"]
    scene.render.resolution_x = args.size
    scene.render.resolution_y = args.size
    scene.render.resolution_percentage = 100
    scene.cycles.pixel_filter_type = "BOX"
    scene.cycles.filter_width = 1.0

    if args.only in (None, "height"):
        layer.material_override = bpy.data.materials["Height Bake"]
        scene.cycles.samples = 16
        scene.cycles.use_denoising = False
        scene.view_settings.view_transform = "Raw"
        scene.render.image_settings.color_mode = "BW"
        scene.render.image_settings.color_depth = "16"
        render(scene, os.path.join(args.out, "height.png"))
        layer.material_override = None

    if args.only in (None, "color"):
        scene.cycles.samples = args.samples
        scene.cycles.use_denoising = True
        scene.view_settings.view_transform = "Standard"
        scene.render.image_settings.color_mode = "RGB"
        scene.render.image_settings.color_depth = "8"
        render(scene, os.path.join(args.out, "color.png"))


main()
