# Road textures for modders

Roads are strips the game lays along each road's path, textured from one image per road type (`Roads.ini`:
`Texture = TRTrainTrack.tga`, files in `Art/Textures/`). This build draws roads with its own shader: a road texture can
be redrawn at a higher resolution, and it can carry a relief map that the map's sun lights and that stands up in
parallax. Track types can also carry a rails overlay for the switches this build lays.

Everything here needs this build. The 2003 game ignores the relief and rails maps.

---

## 1. HD road textures

Save the texture under its own name in `Art/Textures/` (a loose file there replaces the one in the .big; a `.dds` of the
same name is read before a `.tga`). Keep the layout: the image is scaled as a whole, so a 512 texture redrawn at 2048 has
everything at 4x the rows and columns it had.

- **Square, a power of two:** 1024 or 2048 for a 512 original.
- **DXT5 `.dds` with mipmaps**, or a 32-bit TGA. The alpha is the strip's edge, as in the original.
- **The straight strip is what most of a road uses.** Straights, this build's smooth bends (arcs) and its switches all
  take the strip; on a 512 texture its centre is row 85 and its edges are where the original's alpha ends. The other
  tiles (2003's curves, tees, junctions) are only used where this build still falls back to them.

## 2. The relief map: `<name>_NRM`

`TRTrainTrack.tga` -> `TRTrainTrack_NRM.tga` (or `.dds`) beside it, the same size and layout as the road texture.

- **RGB = the surface normal**, 0.5 = flat: red = tilt toward the image's right (+u, along the road), green = tilt toward
  the image's bottom (+v), blue = up. Drawn from your heights, not from the picture's brightness.
- **The shader tilts every bump x3.5** (the same rule as the terrain's normal maps), so draw the normal at about a third
  of the real slope and check it in game.
- **Alpha = the height**, for parallax: 0 = the ground the road lies on, 1 = 1/56 of the texture's width above it (on a
  2048 texture 36.6 pixels; on the train track that is about 41 cm). Raised things only - the road's edges at 0 stay on
  the terrain, and everything above stands up out of the road. Parallax follows the terrain's `UseTerrainPOM` setting and
  fades out with distance as the terrain's does.
- **The colour texture carries no light from one side** once it has a relief map - the sun lights the relief. Keep only
  the darkening in deep crevices.

## 3. Track switches: `<name>_RAILS` and `<name>_RAILS_NRM`

This build lays a track's switch from parts: the through track unbroken, the branch as an arc, and the branch's rails
drawn on top of the through track from `<name>_RAILS`. Without that file the junction is laid as a road merge - where
the through road runs straight (or bends 10 degrees or less) the branch joins on an arc under it and the through road's
own edge band is laid over the mouth; elsewhere the 2003 switch tile is used. A track needs its `_RAILS` map for its
rails to cross.

- **Size:** as wide as the road texture, 1/8 of its width tall (a 512 texture: 512 x 64; 2048: 2048 x 256).
- **Content:** the rails of the straight strip alone, alpha 0 everywhere else. The strip's centre (row 85 of 512) lands on
  this image's middle row; a rail on row 69 of 512 goes on row 16, one on row 101 on row 48 (x4 for a 2048 texture).
- **`<name>_RAILS_NRM`:** the same size and rows, its rails' normals and heights cut from the track's `_NRM`, so the
  switch rails are lit and stand up as the track's own. Without it they draw flat.

## 4. Checking it

The debug panel's `roads` lists every road texture and whether its relief map was found; `roads pom 0` turns the
parallax off, `roads pom 1` back on.
