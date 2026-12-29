# Replacing a shader file

The game draws its ground, water, shadows, lights and effects with the shader files in its `Shaders` folder:
`.vso` (vertex shaders) and `.pso` (pixel shaders). A mod can put its own file of the same name there.

---

## 1. One file, two codes

The game can run on two renderers (Options > Display > Renderer, or `Renderer = DX9` / `Renderer = DX12` in Options.ini without
Generals Online), and each file holds the code for both:

| renderer | reads |
|---|---|
| Direct3D 9 | the file's normal shader model 3 code |
| Direct3D 12 | shader model 5 code, stored in the same file as a comment, which Direct3D 9 skips |

A file straight from `fxc /T ps_3_0` holds the first only. It works on Direct3D 9. On Direct3D 12 everything that shader
would draw is missing, and the log says so (Generals Online's session log, or `d3d12_log.txt` beside Options.ini):

```
[RENDER] d3d12: a shader file has no Direct3D 12 code in it (...); what it draws is missing
```

The eight ground files of the 2003 game (`terrain.pso`, `terrainnoise.pso`, `terrainnoise2.pso`, `roadnoise2.pso`,
`fterrain.pso`, `fterrain0.pso`, `fterrainnoise.pso`, `fterrainnoise2.pso`) are the exception: the game knows EA's versions
of them and draws them itself. A changed one needs its Direct3D 12 code like any other file.

---

## 2. Adding the Direct3D 12 code

You need the shader's HLSL source, Python 3 and the Windows SDK (for `fxc.exe`).

1. Put the source into `GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2/shaders`: `Name_ps.hlsl` for `Name.pso`,
   `Name_vs.hlsl` for `Name.vso`. The main function is called `main`.
2. Compile it for Direct3D 9 into `GeneralsMD/Code/GameEngineDevice/Source/W3DDevice/GameClient/Shaders`:

   ```
   fxc /T ps_3_0 /Fo <that folder>/Name.pso Name_ps.hlsl
   ```

3. Add the second code to the same file:

   ```
   py shaders/tools/shader_twins.py Name.pso
   ```

   It prints `ok` and the sizes, or the line it could not translate.
4. Put the file into the game's `Shaders` folder.

Do steps 2 and 3 again after every change to the source.

---

## 3. What to keep in mind

- Both codes read the same constants and textures: give each constant and sampler its register (`: register(c0)`, `: register(s0)`),
  as the game's own shaders do. The tool prints `BAD` and the name when the two codes disagree about one.
- The tool reads the usual Direct3D 9 texture functions (`tex2D`, `tex2Dlod`, `tex2Dbias`, `tex2Dgrad`, `tex2Dproj`, `texCUBE`,
  `texCUBElod`). `tex2Dproj` is taken as a shadow map test.
- Shaders written in assembly have no HLSL source, so the tool cannot help there.
