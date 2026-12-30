# Gled in a headset

A pupil can render its scene into a VR headset through OpenXR. The headset
rides the pupil's camera base, the controllers move and scale the scene, pick,
shoot and grab along a laser, and work the pupil's overlay on a panel above the
left hand. This was developed with a Meta Quest 3 streamed from a Linux
desktop (X11, NVIDIA) by WiVRn, but nothing in it is specific to them.

## Building

The headset code is in `GledCore/Pupils/PupilXr.{h,cxx}` and is built when
`pkg-config openxr` finds the OpenXR loader and headers (on Fedora,
`openxr-devel`). Without them gled builds as before, and starting a session
prints that gled was built without OpenXR.

`PupilXr` uses the `XR_KHR_opengl_enable` extension with the Xlib binding, on
the pupil's own GL context, so the pupil must run under X11.

## Running

The OpenXR loader finds the runtime from the system's active runtime, or from
`XR_RUNTIME_JSON` when that is set; for WiVRn installed from Flathub that is
the `openxr_wivrn.json` inside the Flatpak's `share/openxr/1`.

- `GLED_XR=1` starts a session for the first pupil that is drawn.
- `PupilInfo` has the buttons **XrStart** and **XrStop**, which start and end
  the session of that pupil at any time.

While the session runs, `PupilInfo::XrWindowSource` chooses what the pupil's
window shows. The source can be changed at any time:

- **Eye** (the default): the middle of the left eye.
- **Own**: the window's own camera view, drawn as without a headset.
- **None**: no picture. The window stays black with the label
  "[ Headset casting in progress ]". The headset's frames neither copy the eye
  nor redraw the window after the switch.

Under Eye and None the window ignores the mouse, whose picks would not match
the picture; keys still go to the pupil.

Environment variables, read when a session starts:

| Variable | Meaning |
|---|---|
| `GLED_XR` | start a session for the first pupil drawn |
| `GLED_XR_SCALE` | metres per gled unit (default 0.2) |
| `GLED_XR_FLY` | flying acceleration of a fully pushed stick, m/s² (default 3) |

`GLED_XR` is a switch: unset, empty or `0` is off, any other value on.

## Riding the camera base

Gled's camera is a camera base, a node in the scene, with the camera's own
transform on top of it. In the headset, the head's tracked pose takes the
place of the camera's transform, so walking around the room is that
transform. The headset rides the camera base, skipping any Camera nodes above
it, raised along its up axis to the camera's height. Without a camera base it
rides the camera, levelled. When the base changes, the terminal gets a line,
`PupilXr: the headset rides 'Travel SMorph'[65577] now.`, or `... rides
nothing now.`; grabs of the ridden node and its parents are refused.

The room stands on a platform carried by the camera base, `YrRig` in
`GledCore/RnrBase`. Your place relative to the base, in the base's own frame,
stays fixed while the base moves and turns. It changes only when you walk,
fly, grab, or press A.

`PupilInfo::XrTilt` says what happens when the camera base tilts:

- **Ride** (the default): the base's tilts reach the head. The base's up
  stays the room's up and the world tilts around you, as in a car or on a
  roller coaster.
- **Level**: the tilts are undone about the base's place. The base's up of
  the moment Level was chosen stays up, and only its position and heading
  reach you.

It can be changed in the GUI or from a macro at any time and takes effect at
the next frame.

## Cheat sheet

Index finger: trigger. Middle finger: grip. Each hand works on its own.

| Doing | To | Do |
|---|---|---|
| nothing held | take a node at the hand | grip next to it (within 5 cm) |
| | take a node far away | aim the laser, trigger (the handle glows pale yellow when aimed at) |
| | move, turn, scale the scene | grip in empty space; both grips scale and turn |
| | fly | left stick: forward and back, sideways; right stick: turn, up and down |
| holding (blue) | move and turn it | move the hand |
| | adjust its knobs (cyan) | press the other button too; then hand height: W, laser tilt: S, twist: T |
| | back to moving | release either button |
| | carry it while flying (red) | B (right hand) or Y (left), short; again to leave it in place |
| | undo | B or Y, held: back to the last switch, again for earlier ones, to the grab |
| | let go | release both buttons |
| always | recenter | A, short (realign without a spirit) or held |
| | panel above the left hand | X; the right laser and trigger work it |
| | end the session | left menu button |

The readout of a holding hand shows x, y and z in the parent and the
knobs: the value now on the left, the last 6 s, and the value an undo goes
back to as a line and on the right. It stands beside the held node, at the
hand or at the laser's end, on the side of it toward your line of sight,
so it does not cover the node; it changes side when the node crosses that
line by 5 degrees. With both hands holding, the two readouts go outward. `PupilInfo::XrDialZone` and `XrDialRate`
scale the adjusting dead zones and speed; `XrPick` turns picking off or adds
the hover glow ("Pick" on the panel shows it).

## Controls

For Oculus Touch controllers:

| Control | Action |
|---|---|
| grip, one hand | hold the node at the hand, or carry the scene with the hand, kept level |
| grips, both hands | also turn and scale the scene by the hands' distance |
| left trigger | held, it grabs what the left laser points at |
| A, short press | with a spirit: recenter; without one: realign, turning the scene about the head so the camera base faces the gaze |
| A, held 0.6 s | recenter: the camera point at the head, facing the gaze, at the starting scale; after entering a marker, the marker's place at the head instead (see Markers) |
| right trigger | the right laser picks, as mouse button 1; held, it grabs |
| grip and trigger of a hand that holds | adjust the held node by the hand's motion |
| B, Y while their hand holds | short: carry the node or leave it; held 0.6 s: undo one step |
| B | as mouse button 3, which shoots in Tringula |
| X | show or hide the overlay panel above the left hand |
| Y, left and right stick clicks | the buttons bound in `PupilInfo` |
| left menu button | end the session |
| sticks | to the pupil's spirit, or fly |

**Sticks.** When the pupil has an event handler (a spirit), the sticks go to
it through `PupilInfo`; Tringula's `TringuCam` reads them like its keys: left
y forward and back, left x sideways, right x turns, right y up and down.
Without a spirit the sticks fly the platform: left y accelerates along the
gaze and left x slides sideways, at up to 2 m a second, both kept level;
right x turns about the head, at up to 1.6 radians, about 90 degrees, a
second; right y moves down when pushed and up when pulled, at up to 1 m a
second, slowly near the middle. Pushed within about 27 degrees of sideways
the right stick only turns, and within 27 degrees of up or down it only
climbs, so a turn does not bob.

**The lasers** come from both controllers. The right one's events go to the
overlay panel, where it works the overlay's widgets as the mouse does, or to
the pupil's spirit, with the laser as the mouse ray. The left one only grabs.

**Grabbing.** `PupilInfo::XrPick` says whether the hands take nodes: `Off`
(the grips always carry the scene, as in coaster), `Press` (the default) or
`Hover`, which also shows what the lasers point at. "Pick" on the panel
(`xr_tools.C`) shows the mode, eg "Pick: Press", and a press of it steps to
the next one; it is a `WGlValuator` on `XrPick`, which shows an enum
member by its constant's name and steps it on a press. Each hand holds one node. A trigger grabs
the node its laser points at; for the right one, when nothing takes the
press. Without a
spirit, a grip that closes with a node within 5 cm of the hand takes that
node; when no node is that close, the grip carries the scene as before. Of
the nodes within 5 cm of the nearest hit, the one deepest in the scene is
taken, so a part wins over the whole it is in. The camera base and its
parents cannot be grabbed, and a node the other hand holds is not taken.
Such a refused grab gives three short pulses in that hand, and the log says
which node was refused and why.

The node moves and turns with the hand, rigidly, while the button that took
it or the hand's other one stays down; it is let go when both are up. The
laser ends at a node held on it, and is a short stub for a node held at the
hand. By default the node is left in the world when the scene moves: flying
or riding brings you to it or away. A short press of B (right hand) or Y
(left) toggles carrying it along. Either way it stays in the hand when the
other hand moves one of its parents, as a point of a seed the other hand
holds, in each frame: the hand whose node lies deeper moves after the other. Held for 0.6 s, B or Y undoes: it puts the
node and its knobs back as they were at the last switch between moving and
adjusting, or, when nothing changed since, at the one before, back to the
grab.

**Handles and colours.** A `ZRlHandleStyle` above a `WSSeed` in the scene,
with a `HandleR` above zero, makes it draw a collar around its tube at each
point, of the point's width plus `HandleR`, for a laser or a grip to take the
point by, also through its middle. Linked as `PupilInfo::XrHandles`, the
style's colours show on the handles and the lasers what the hands do: yellow
free, glowing pale yellow when a laser points at it (what the trigger would
take, with `XrPick` at `Hover`), blue held, cyan adjusting, red carried,
purple adjusting a carried one. An idle laser is grey. For hover a free laser picks
along itself when it moved by 3 mm or 0.3 degrees in the scene, and ends
where it hits the node it would take, with a disk there and the node's name
beside it. While its picks come from the right eye's render, as below, it
may pick in every frame, and a still laser picks again after 8 frames; while
they walk the scene, it picks on every fourth frame at most, and a still
laser every 32. A pick still unanswered gets 3 frames before another
replaces it. A trigger take takes the node the laser shows, without a pick
of its own, when that answer was picked at most 2 frames before or the laser
stayed within 1 cm and 1 degree since; else it picks. The pick runs after the frame is handed over to the
runtime, in time `xrWaitFrame` would otherwise idle, and the next frame shows its
result: a pick in the frame made the frame's hand-over late, and what moves
with a hand then stepped. `PupilXr`'s frame-rate line gives that
time as "after the hand-over", part of "between frames". The pick draws
again, with the laser as the camera, the parts the right eye's render
listed, each with the node it belongs to, so it does not walk the scene;
its answer is read back in the next frame, without waiting for the
graphics card. When that list cannot serve, for instance because a
renderer drew with GL directly, the pick walks the scene as before.
`GLED_XR_QUEUE_PICK=0` makes it always walk; `GLED_XR_PICK_CHECK=1` makes
both picks and prints where they differ. A line after the frame-rate line
counts these picks and why any were refused.

**Adjusting.** With both of a holding hand's buttons down, the node stays
put and the hand's motion works up to three members
of the node that `PupilInfo::XrKnobs` names, eg `"W S T"`: the height of
the hand the first, the laser's tilt up or down the second, and its roll the
third, clockwise up; `-` leaves one out. A knob works a numeric member that
has a set method. A knob's value stays within the range of the member's
widget, when the widget has one. An integral member moves in whole steps.
Moved slowly, 20 cm, 60 and 90 degrees double a value; faster motion changes
it up to three times as much.
Small motions, 8 mm and 2 degrees, do nothing, and slow drift is absorbed.
`PupilInfo::XrDialZone` and `XrDialRate` scale the dead zones and the speed,
from the next grab. With the other button already down at the grab, the
node starts adjusting. Releasing either button moves the node with the hand
again, from where it is.

**Bindings.** `PupilInfo`'s links `XrBindY`, `XrBindLStick` and
`XrBindRStick` take a `WGlButton`; Y and the stick clicks send that button's
callback, as clicking it does. `GledCore/macros/xr_tools.C` puts buttons for
riding a node, leaving it, starting and stopping an eventor, the tilt and
recentering on the pupil's overlay, where the panel shows them, and binds
three of them.

**Markers.** A `WGlMarker` is a `WGlButton` in the scene: a sphere, pulsing,
with a region around it, a column about the marker's z axis, drawn as a
faint wall with a ring on its floor. Walking or flying the head into the
region pushes it: it sends its callback, both hands feel a light pulse, and
the log says `PupilXr: entered` and the marker. Leaving the region calls the
marker's `LeaveMethodName` on the same target, with a lighter pulse and
`PupilXr: left`; it takes 5 % of the radius beyond the edge. The last
marker entered is where holding A returns to: its place at the head, at the
height of the camera point, its x along the gaze. Holding A under another
camera base than the one it was entered under drops it. Inside the region
the sphere pulses twice as fast and paler, and the ring is brighter.
`Radius` is the sphere's; `Region` is the column's radius, `RegionBelow`
and `RegionAbove` how far it reaches below and above the marker, all in the
marker's frame; `Pulse` is the period in seconds and `RegionAlpha` the
wall's opacity, 0 for no region drawn. Without focus or tracking the head is
not placed and what it was in is kept: losing focus is not leaving, and
when it comes back the head has entered and left what changed. A laser
takes a marker as it takes any node. The pupil finds the markers in its
scenes every 30 frames, skipping those not drawn; `PupilXr`'s frame-rate
line gives the time it takes.

## Demos

- `Var1/demos/tringula.C` — drive and shoot over Tringula with the sticks.
- `Geom1/demos/WS_demo.C(lift)` — ride the weaver symbol: Ride on the panel
  or the left stick's click sets the travelling sphere as the camera base, and
  Y starts the eventor. `lift` waves the seed out of its plane so that it
  rolls. Under `GLED_XR` the eventor beats every 11 ms, about once per headset
  frame. The seed's points have collars to grab: move and turn them with the
  hand, and change their width, spread and tension with the sticks.
- `Geom1/demos/WS_gallery.C` — a corridor of six weaver symbols, a marker
  before each, 0.8 m apart; entering a marker's region starts its symbol's
  flow and leaving it stops the flow. Walk, or fly with the left stick.
- `Geom1/demos/coaster.C(mpu, flight)` — a roller coaster with a banked track
  in a landscape. The cart's seat is the camera base, and Y stops and starts
  the ride. `mpu` is metres per gled
  unit, matching `GLED_XR_SCALE`; with `flight` the cart is banked by the felt
  force as it rides (`WSWalker`'s flight mode) instead of by the track.

A simulation that moves the camera base should beat about as often as the
headset draws (90 Hz on a Quest 3): the headset renders every frame from the
lenses' current state, and a slower beat shows as a jerky ride.

## Tests

`test/regress/yr_rig.C` checks `YrRig` without a headset,
`test/regress/yr_grab.C` the grabbing (`YrGrab`), and
`test/regress/ws_motion.C` the motion along a `WSSeed` and the walker's
banking, and `test/regress/cortex.C` what the hands, the head and the markers
do frame by frame; all run under `saturn`. See `test/README.md`.
