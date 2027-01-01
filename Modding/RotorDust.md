# The dust under a landing helicopter

A Helix that lands, stands on the ground with its rotor running, or takes off blows rings of dust outward over the
ground. In the 2003 game this was one flat picture that grew. The engine now draws it itself, wherever the game asks for
the particle system named `HelixRotorWashRing`.

---

## 1. Which helicopters have it

The line is in the helicopter's `ChinookAIUpdate` module:

```
Behavior = ChinookAIUpdate ModuleTag_07
  ...
  RotorWashParticleSystem = HelixRotorWashRing
End
```

- In Zero Hour only the five Helixes have this line. The American Chinook has none, so it raises no dust.
- Any helicopter with that module can have the dust: give it the line above.
- **Your own effect:** name another particle system there. The engine draws it as your INI says, as always.

The settings of `HelixRotorWashRing` in `ParticleSystem.ini` (picture, size, colours) no longer show. The engine uses the
system only to know where and when there is dust.

## 2. What it looks like

- **Colour:** the ground's own under the helicopter, half of it paler. On grass the dust is brown, as from the soil below.
  On snow there is more of it. Over water it is pale spray on the surface.
- **Slopes:** it follows the ground.
- **Edges:** it fades out where it meets the ground, a building or a tree. It is never cut off in a straight line.
- **Light:** the map's own. At night it is darker, and a little brighter than the ground.

It looks the same with any graphics options, and with Direct3D 9 and Direct3D 12.

## 3. Your own picture

`Art/Textures/EXRotorDust.tga` holds four puffs of smoke in a square, two by two. Each puff takes one at random.

- The picture's alpha is the thickness of the smoke. Green is its light and shade: about 0.75 changes nothing.
- Leave a narrow empty edge round each of the four, or they run into each other.
- Keep it grey. The colour comes from the ground.

## 4. When the old ring comes back

The flat ring of the 2003 game is drawn instead when something is missing: `EXRotorDust.tga`, `shaders/RotorDust.vso`,
`shaders/RotorDust.pso`, or a graphics card that cannot hand over the scene's depth.
