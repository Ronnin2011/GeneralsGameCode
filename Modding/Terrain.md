# Terrain textures for modders

Zero Hour's ground is painted from terrain sheets: TGA images in `Art/Terrain/`, each cut into square tiles of
64 pixels. A map stores which sheets it uses and how many tiles across each one is (its layout: 4x4, 6x6, 8x8...).
This build keeps that layout and lets each tile carry more pixels, so a sheet can be redrawn at a higher resolution
without touching a single map. On top of that, each sheet can have a normal map that lights its bumps with the map's
sun, a height for parallax, and steep ground is mapped from the side it faces instead of being stretched.

Everything here needs this build. The 2003 game cannot read a sheet whose tiles are not 64 pixels, and it ignores
normal maps.

---

## 1. HD sheets

Keep the sheet's layout and make every tile bigger. A vanilla 4x4 sheet is 256 x 256 (4 tiles of 64); the same sheet
at 2x is 512 x 512 (tiles of 128), at 4x 1024 x 1024 (tiles of 256). Save it under the same name in `Art/Terrain/`
(a loose file there replaces the one in the .big) and every map that uses it picks it up.

The rules:

- **Square, and the same layout.** Width and height must both divide by the layout's tile count (4 for a 4x4).
- **Square tiles, a power of two:** 64, 128, 256, 512. A 4x4 sheet at 768 (tiles of 192) is refused.
- **TGA, 24 or 32 bits**, uncompressed or RLE.
- **Saved bottom-left** (the TGA default, as the shipped sheets are). The sheet loader does not read TGA's top-left
  flag, so a top-left file lands upside down.
- **At most 2048 pixels** (see section 2).

| Sheet | Layout | Image | Tile |
|---|---|---|---|
| vanilla | 4x4 | 256 x 256 | 64 |
| 2x | 4x4 | 512 x 512 | 128 |
| 4x | 4x4 | 1024 x 1024 | 256 |
| 4x | 6x6 | 1536 x 1536 | 256 |
| 4x | 8x8 | 2048 x 2048 | 256 |

**How much is enough.** A 4x4 sheet repeats every 80 world units. At 1920 x 1080 with the default camera that is about
430 screen pixels, so a 1024 sheet is mostly seen at its 512 mip; its full detail shows only zoomed in. 2x is the
smallest step that reads as sharper than vanilla; 4x pays off on ground the camera gets close to.

Blend-edge sheets follow the same rules.

## 2. The atlas: what a map can hold

At map load the engine packs every sheet the map uses into atlas pages 4096 pixels wide and up to 4096 tall, each sheet
with 8 pixels of padding. Every page is one more pass over the terrain each frame, so a map's sheets should fit on as
few pages as possible: one 4096 page holds, for example, nine 1024 sheets plus eight 512 ones.

- The largest sheet is 2048 (2048 + 8 fits a page; 4096 + 8 does not).
- Normal maps are read on the first four pages only. A sheet packed on a fifth page is lit flat.
- Maps keep their cliff UVs in the old 2048-wide units; the game and WorldBuilder convert on load and save, so maps
  made with the 2003 WorldBuilder keep working.

## 3. WorldBuilder: new HD sheets

For a sheet that replaces an existing one, nothing changes: the map already stores the layout.

For a new sheet, WorldBuilder cannot tell from the size alone whether 1024 x 1024 means 16x16 tiles of 64 or 4x4 tiles
of 256. Put the layout in the file name: `MyRock_4x4.tga`, `MyDirt_8x8.tga`. WorldBuilder reads the `NxN` in the name;
without one it assumes 64-pixel tiles, as the 2003 tool did. Save the map after importing.

## 4. Normal maps

Put the normal map next to the sheet, named after it with `_NRM`: `TMCliff12a.tga` -> `TMCliff12a_NRM.dds` (read
first) or `TMCliff12a_NRM.tga`. Without one the sheet is lit flat, exactly as in 2003.

- **Exactly the sheet's size.** A 512 sheet needs a 512 normal map. Any other size is skipped without a message and
  the sheet is lit flat.
- **DDS:** DXT1 or DXT5 only (uncompressed DDS is refused; use TGA for that). **TGA:** 24 or 32 bits, uncompressed
  or RLE; here top-left and bottom-left both work.
- **Channels:** red = toward the image's right, green = toward the image's BOTTOM (what most tools call the DirectX
  convention; a Blender or Unity map needs its green inverted), blue = up out of the ground.
- **Alpha = height** for parallax (section 6): 255 = the top surface, lower = deeper. A 24-bit TGA or DXT1 has no
  height. An alpha that averages under 8 is taken as unset and treated as 255.

### The strength: every bump x 3.5

The game multiplies every bump's tilt by **3.5** before lighting it. The maps' ambient light is strong, so the sun is
only about a third of flat ground's light; at 1 the bumps showed half the depth the 2003 lighting gave its slopes.
So bake flatter than you would for another engine:

| Tilt in your map | Lit as |
|---|---|
| 5 degrees | 17 degrees |
| 10 degrees | 32 degrees |
| 20 degrees | 52 degrees |
| 30 degrees | 64 degrees |
| 45 degrees | 74 degrees (shadow sides near black) |

The light is the map's ambient plus its sun on the bump, measured against what the ground's own slope already gets:
a flat normal map changes nothing, a bump only moves light around on the slope it sits on.

### Where the relief comes from

- **From real height:** a scan's displacement, a sculpt, a bake. These read as rock and earth.
- **Never from the picture's brightness.** A brightness-to-normal filter treats bright as high: every bright speck
  becomes a bump and every painted shadow a pit. At x 3.5 a photo or AI-made sheet treated that way turns into
  crinkled foil, and the specks shimmer as the camera moves. A photo already has its light painted in; give it relief
  only from its shapes (a shape-estimation tool, or a hand-painted height), or none.
- **At a size the camera can see.** A sheet's detail smaller than about 2 screen pixels (section 1: 4x4 sheet ~430 px
  wide at the default camera) does not read as relief; in a normal map it reads as grain.

## 5. Steep ground

On slopes, the 2003 game stretched the sheet down the face. This build maps steep ground from the side it faces:

- under 35 degrees: from above, as before;
- over 55 degrees: from the side, the image's right along the face and the image's top UP the face;
- between: blended.

So a cliff sheet should be painted as seen face-on, up at the top. Its normal map turns with it.

## 6. Parallax (POM)

With **Terrain Relief** on in the options (`DX9UseTerrainPOM = yes` in Options.ini), the normal map's alpha pushes
the ground in: alpha 0 is the deepest point, 3 world units down. It fades out between 200 and 800 world
units from the camera, and works only on ground mapped from above, not on steep faces (section 5). One depth serves
every sheet, so a sheet's alpha range is its relief: a lawn's alpha stays near the top, a rock field's goes deep.

To give a sheet parallax:

1. Make a greyscale height map of the sheet, the same size: white = the highest point (a rock's top), darker = lower
   (the soil between). Take it from the same source as the normal map - a scan's displacement, a sculpt, or heights
   integrated from the normal map - never from the picture's brightness (section 4).
2. Squeeze its range to the depth you want: white stays 255; the lowest point at 128 is 1.5 units deep, at 204 about
   0.6 (a lawn).
3. Put it in the normal map's alpha and save as a 32-bit TGA or a DXT5 DDS (a 24-bit TGA or DXT1 has no alpha, so no
   parallax).

The same sheet with Terrain Relief off draws with its normal map alone, so players without it lose nothing else.

## 7. When it does not work

A debug build logs every sheet a map loads:

```text
MapTerrainTexture: kind=Base class=Grass path=Art\Terrain\TSGrass.tga logicalWidth=4 numTiles=16 tilePixelExtent=256 firstTile=0 load=ok
```

| What you see | Why |
|---|---|
| `load=open_failed` | the file is not where the map's terrain class points |
| `load=invalid_layout` | sides do not divide by the layout, tiles are not square or not a power of two, or not 24/32-bit TGA |
| the sheet upside down | the TGA was saved top-left (section 1) |
| a new sheet tiled wrong in WorldBuilder | no `_NxN` in its name (section 3) |
| the bumps gone | the normal map's size differs from the sheet's, it is DDS other than DXT1/DXT5, or the sheet sits past the fourth atlas page |
| black-sided bumps, grain | the normal map is too strong for x 3.5, or made from the picture's brightness (section 4) |
