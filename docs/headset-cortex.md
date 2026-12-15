# How the headset turns your hands into actions

In every headset frame, 90 a second on a Quest 3, gled reads the two
controllers and the head, works out what you are doing, and acts on it.
What you are doing can be a press, a grip, pointing at something or
standing somewhere. Acting can be taking a node, clicking on the panel or
moving the scene. This page follows one grab through that, then names the
pieces, for those who change or extend the code. What the controls do is
in `docs/headset.md`.

## One grab, frame by frame

In `WS_demo.C` you point the right laser at a point of the weaver symbol
and pull the trigger.

1. **Reading.** `PupilXr`, the headset's pupil, asks OpenXR for the poses
   and buttons of the hands and the head. Each sensor's values go into a
   plain record, a *Datum*. The three Datums go into a new *Impressio*, the
   record of this frame.
2. **Recognising.** Small units called *perceptos* look at the Datums. The
   right trigger's percepto sees its value cross the threshold and writes
   into the Impressio that the trigger went down. With the pick mode at
   Hover, another percepto has been writing which node the laser points
   at.
3. **Acting.** Units called *intentios* read the Impressio and act, one
   after the other in a fixed order. The panel's intentio leaves the
   trigger alone, as the laser is not on the panel. The laser's intentio
   offers the press to the scene's handlers; `WS_demo.C` has none, so none
   takes it. Then the right hand's hold picks along the laser, finds the
   point, and takes it. Intentios act through an *effector* that the pupil
   gives them: picking with GL, sending MIRs, pulsing a controller.
4. **Holding.** Taking the point, the hold also takes three parts of the
   right hand: the trigger, the grip and the aim. While it has them, no
   other intentio uses them: the grip does not carry the scene, and the
   laser's intentio does not pass the trigger's release to the scene. The
   book of who holds which part is the *Tabula*. The hold also asks that
   the right laser stop showing what it points at, since the laser is busy.
5. **Following.** In every frame after, the hold moves the point with the
   hand, with one MIR per frame.
6. **Letting go.** When the trigger is released, the hold gives the three
   parts back and withdraws its ask. The parts count as held to the end of
   that frame, so no other unit reacts to the release; they are free in the
   next frame.
7. **Remembering.** Each Impressio is kept for 6 s, in the *Memoria*. The
   lasers, the panel, the readout beside the held node, and the disk and
   the name where a hovering laser hits, are drawn from these records
   alone.

The *Cortex* holds the perceptos, the intentios and the Tabula, and runs
them in every frame.

## The names

| what it is | name | file |
|---|---|---|
| one sensor's values in one frame | `Datum` | `Stones/Datum.h` |
| one frame as perceived: its data and what the units made of them | `Impressio` | `Stones/Impressio.h` |
| the frames of the last 6 s | `Memoria` | `Stones/Memoria.h` |
| a unit that recognises something | `Percepto` | `RnrBase/Percepto.h` |
| a unit that acts | `Intentio` | `RnrBase/Intentio.h` |
| what the intentios act through, given by the pupil | `Intentio::Effector` | `RnrBase/Intentio.h` |
| the book of which intentio holds which part of a hand | `Tabula` | `RnrBase/Tabula.h` |
| one line of it: the holder, and the frame it took the part in | `Possessio` | `Stones/Possessio.h` |
| holds the units and runs them | `Cortex` | `RnrBase/Cortex.h` |

The files are in `libsets/GledCore`. Nothing in `RnrBase/` knows OpenXR or
GL: `Pupils/PupilXr.cxx` does the reading and gives the effector.
`test/regress/cortex.C` runs the Cortex on scripted frames under `saturn`,
with an effector that records what the intentios did.

An Impressio names nodes by their IDs, never by pointers, since a node can
go away between frames.

## Who gets a button first

A hand has four parts that intentios take: the trigger, the grip, the upper
button (B or Y) and the aim. A press is not taken: any unit may read it. An
intentio that wants a button to itself takes the part the button belongs
to, and gives it back when its act ends. When two intentios want the same
part, the one earlier in the order gets it:

| order | intentio | parts it takes | what it does |
|---|---|---|---|
| 1 | `RigIntentio` | grip | carries the scene with a grip that no hold took, recenters on A, flies with the sticks |
| 2 | `PanelIntentio` | right aim and trigger | shows the panel on X; the right laser works the panel's buttons |
| 3 | `LaserIntentio` | right trigger and upper button | passes the right trigger to the scene's handlers; B shoots |
| 4, 5 | `HoldIntentio`, left and right | grip, trigger, aim, upper button | takes a node with a grip or a laser, and moves or adjusts it |
| 6 | `BindIntentio` | left upper button | Y and the stick clicks press the buttons bound to them |
| 7 | `MarkerIntentio` | none | pushes the markers you walk into and out of |

Each frame, all intentios first *intend* and then *act*, both in this
order. Intending, the holds see B, Y and the grips before the bindings and
the rig do. Acting, the rig places the scene first, so that the lasers
pick in this frame's placement. Losing focus, as when the headset comes
off, frees every part.

## Attention: what is perceived

Not every percepto runs all the time. Each has a *standing*: suppressed,
normal or promoted. A suppressed percepto does not run, and the promoted
ones run before the others. A standing comes from two places:

- **Your settings** give the base. The pick mode at Hover makes the
  perceptos of what the lasers point at normal; otherwise they are
  suppressed.
- **An action** can ask for another standing while it lasts. A hold
  suppresses its own laser's pointing, the panel suppresses the right
  laser's while the laser is on it, and hiding the panel with X suppresses
  the percepto that places the panel.

An ask to suppress wins over an ask to promote, and both win over the base.
When a percepto runs again after being suppressed, it first forgets what
went stale, so a button still held down is not a new press. Each Impressio
records the standings of its frame.

## Markers: where you are

A `WGlMarker` in the scene has a region, a column standing on the floor.
In `WS_gallery.C`, walking into a station's column starts its symbol's
flow, and walking out stops it.

The place percepto, `PlacePercepto`, gets the markers from the pupil every
30 frames and places your head among them in every frame. It writes into
the Impressio which regions you are in, and which you entered and left in
this frame. Then `MarkerIntentio` calls the leave method of each marker you
left and the callback of each one you entered, in that order, so that
stepping from one region into the next stops the one before the other
starts.

Being in a region is a state. When your head cannot be placed, because the
headset lost focus or tracking or the percepto is suppressed, what you were
in is kept. When it can be placed again, you have entered and left what
changed in between.

The pupil finds the markers by walking its scenes the way the renderer
draws them, skipping what is not drawn.

## Adding a unit

A new percepto derives from `Percepto`. It gives its kind and hand to the
base class and implements `Perceive(Impressio&, Cortex&)`. When what it
keeps between frames can go stale while it is suppressed, it also
implements `Resume`. A new kind goes at the end of `Impressio::Kind_e`.

A new intentio derives from `Intentio` and implements `Intend`, `Act` or
both. The base class gives it `Take`, `GiveBack`, `Free` and `Mine` for the
parts of a hand, and `Ask` and `Withdraw` for standings.

Both are created in `Cortex::Cortex`, and an intentio's place there is its
priority. Whatever a unit needs from the pupil goes into
`Intentio::Effector`, and the test's effector in `cortex.C` gets it too.
