# Notes on individual glasses

What some glasses do and how their parameters work, beyond what their GUI
shows.

## GledCore

### ZBigSky

The sky of a pupil, linked as `PupilInfo::BigSky`, so two pupils on one
scene can have different skies. The pupil draws it once per view before its
scenes: in the window, in each stereo eye and in each eye of a headset. It is
turned by the view's rotation only, so it does not move as the camera moves,
and it is drawn unlit, without depth test or depth writes, with both faces
filled, and not cut by the near and far planes. A ZBigSky in a list that is
drawn draws nothing; keep it where nothing draws it, as the coaster keeps it
in a node with `RnrElements` off. An orthographic pupil draws no sky.

Its content is a gradient by elevation, linear from `Horizon` at the
horizon to `Zenith` overhead, and from `Ground` just below the horizon to
`Nadir` underneath; a sky without a step has `Ground` equal to `Horizon`.
An image linked as `Image`, a ZImage, replaces the gradient. It covers the
whole sphere: its middle column lies along the sky's +x, its top row at the
zenith, and it is not mirrored when seen from inside, so the image moves to
the left as the view turns right. `Color` multiplies either, by the image's
env mode, and a `ZGlColorFader` linked as `Fader` fades the sky. The same
fader can also be the scene's mod. `Rot` turns the sky's frame, z up, in the
pupil's world. In POV-Ray the sky is a `sky_sphere` with the gradient or
the image as a spherical image map. `Geom1/demos/coaster.C` uses a gradient.

### ZGlBlending::RnrAlgo

Says where the draws under a blending go:

- `RA_InPlace`, the default: where they are in the tree, as without the
  blended pass.
- `RA_Sorted`: held back, and drawn after everything else in the scene, far
  to near by each lens's origin, or by its cull-box centre when it has one.
  Use it for translucent things that overlap, such as clouds or tubes. They
  are sorted as single points, so objects that lie inside each other can
  come out in the wrong order.
- `RA_Ordered`: held back too, but drawn in tree order, before the sorted
  ones. Use it for what must come first, or must not swap as the view moves:
  a sky dome, a distant sun, flat panels in the scene.

The innermost `ZGlBlending` whose `BlendOp` is not Nop decides. Held-back
draws are made with depth writes off, unless the innermost blending among
their mods whose `DepthMaskOp` is not Nop has it On, as the coaster's
cumuli do; `ZGlBlending` is the only mod that sets the depth mask. They start
from the GL state at the start of the scene, with the scene's lamps on, so
give them their own mods rather than relying on state left by other parts of
the scene.

Draws are always made in place in picking, in display lists, in the
pupil's overlay, under a `ZGlPerspective` or a `ZRlNameStack`, and for
lamps. A renderer whose PreDraw moves the GL modelview without going
through the position stack, as `Extendio`'s does, would be held back to a
wrong place; `GLED_RNR_CHECK=1` reports it. `GLED_RNR_BLENDED=0` turns the
pass off. `Geom1/demos/coaster.C` uses both kinds for its sun and clouds.

### ZRlHandleStyle

A render modifier for the handles that renderers draw to grab things by:
`HandleR` sets their size, and zero, the default, draws none. Placed in a
list before a `WSSeed`, it gives the seed's points collars. The six colours
are for what a headset's hand does with a handle: free, pointed at, held,
adjusted, carried, and carried while adjusted. A pupil shows them when the
style is linked as `PupilInfo::XrHandles`; see `headset.md`.

## Geom1

### GForger

Makes a random fractal terrain. `Forge()` puts the heights into the linked
`RectTerrain` and, if an image is linked, a grayscale copy into the linked
`ZImage`.

The heights are fractional Brownian motion made by spectral synthesis. A
`Mesh` x `Mesh` grid of frequencies gets Gaussian random amplitudes scaled by
f^-(4 - `Dimension`), and an inverse FFT takes it back to a height field. The
power spectrum of the heights then falls as f^-(8 - 2 `Dimension`).
`Dimension` is the fractal dimension of the surface, from 2 (smooth) to 3
(rough). The height field is periodic, so copies of it tile without seams.

The heights are scaled to [0, 1] and raised to `Power`. A `Power` above 1
flattens the lowlands and sharpens the peaks.

With `Craters` on, craters are added: `CraterDensity` craters per 1/100 of
the map area, with radii from 0.4% to 10% of the map size (at least two
cells), and the number of craters above radius r falling as r^-2. Each
crater is a bowl with a raised rim. `CraterHeight` is the depth of the
largest craters as a fraction of the height range; the depth of a crater is
proportional to its radius. Craters wrap around the edges like the terrain.

The result is scaled to [0, 1] again and multiplied by `ZFactor` in the
terrain.

`Seed` 0 takes a random seed. `Forge()` stores the seed it used in `Seed`, so
forging again gives the same terrain. `Mesh` is rounded up to a power of two,
and the value used is stored in `Mesh`.

### RectTerrain::Edenify()

Demonstrates `SetFromHisto()` and `Smooth()`: fills a `TH2F` with a garden on
a mount in a plain, with four rivers flowing out of it, draws the histogram
into the canvas "Eden" and takes the terrain from it. Set `Ribbon` to
`terrain.pov` for the colors. The demo `Geom1/eden.C` sets it up.

## Tmp1

### TabletReader

Reads a drawing tablet through the kernel's evdev interface and turns pen
strokes into `TabletStroke`s of the linked `TabletStrokeList`. The first pad
button starts a new stroke list, the second ends it.

`PenDevice` and `PadDevice` are `/dev/input/eventN` paths. Empty means: take
the first input device that reports a pen with pressure, and the device of
the same tablet (same vendor and product) that has buttons. With `Grab`, the
devices are grabbed while reading, so the desktop does not get the events.

The devices are readable by root and the `input` group. The udev rule

    SUBSYSTEM=="input", ENV{ID_INPUT_TABLET}=="1", TAG+="uaccess"

gives the user logged in at the console access to tablets only.
