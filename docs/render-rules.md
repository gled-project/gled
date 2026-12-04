# Render rules

The renderer of a glass has three calls: `PreDraw`, `Draw` and `PostDraw`.
The render rules say in which order the driver calls them for a lens, around
its elements and around the lenses it links to. The driver puts that order
together once per lens, as the lens's program, and again when the lens, or
anything the program was built from, changes.

## The rules file

Each libset has one rules file per render backend, `Rnr/<Backend>/rules`,
next to its renderers: `Rnr/GL/rules` for GL. The file is embedded in the
renderer library of the libset when it is built, in its glue
(`glue/<LibSet>_Rnr_<Backend>_LibSet.cxx`), so nothing is read at run time.
The glue depends on the file: after an edit, `make` rebuilds only the
renderer glue of that libset. A libset whose glasses need no rules of their
own needs no file.

The rules of all libsets for one backend make one table. Each backend has its
own files, so another backend can give the same glass a different rule.

This is GledCore's `Rnr/GL/rules`:

```
# Render rules of GledCore for the GL backend.

mods = LampLink WGlFrameStyle ZGlBlending ZGlClipPlane ZGlColorFader ZGlLightModel \
       ZGlMaterial ZGlPerspective ZRlFont ZRlNameStack ZRlNodeMarkup

{mods}.self      = mod
ZNodeLink.self   = frame-only
ZNodeLink.Lens   = instance
Scene.GlobLamps  = wrap-all
Text.Font        = wrap-self
```

## Syntax

- `#` starts a comment, which runs to the end of the line.
- A `\` at the end of a line continues the line on the next one.
- `name = words` defines a variable, a list of words. The name is a plain
  identifier.
- A rule is `<Glass>.self = <kind>`, for the glass class, or
  `<Glass>.<Link> = <kind>`, for one of its links. `<Link>` is the name of
  the link member without its prefix, as in the catalog: `Texture` for
  `mTexture`.
- `{name}` on the left side stands for each word of the variable in turn,
  which makes one rule per word. It can stand anywhere on the left side: Var1
  has `Tringula.{lists} = draw-here`. A variable must be defined before it is
  used.
- The right side of a rule is one kind, from the two tables below.
- A value in parentheses, `(func args)`, is kept for rules that will take
  arguments. No rule takes any yet, and the loader rejects it.

## Kinds for a glass

A glass with no rule, in its class or in a parent, draws in this order: its
own pre, its draw, its children, its own post. Its children are the lenses
its links draw there (`draw-here`, `draw-elements`, `instance`), followed by
its own elements when it is a list.

| kind | what the lens does |
|---|---|
| `default` | pre, draw, children, post. Write it to stop a subclass from inheriting its parent's rule. |
| `children-first` | pre, children, draw, post. `ZGeoNode` has it. |
| `mod` | only its draw: no pre, no post, and not its elements. |
| `frame-only` | pre, children, post, and no draw. `ZNodeLink` has it: its pre and post set up its frame, and the lens it links to is drawn in that frame. |
| `none` | nothing of its own: no pre, draw or post, and not its elements. `ZGlShader` has it, since only a `ZGlProgram` uses it. |

The rules on the links of a glass apply whatever its kind: the texture of
Alice's `PRSBase`, a mod, wraps its draw.

A mod is a glass that sets render state, such as a material, a blending or a
font. Its `Draw` sets the state and leaves it set for what comes after it in
the same list. When a mod is the target of a `wrap-self` or `wrap-all` link,
or the `RnrMod` of a `ZNode`, its `PreDraw` sets the state and its
`PostDraw` restores it. Give `mod` to every glass whose `Draw` leaves state
behind: the driver needs to know them when it holds back blended draws and
when it decides whether a subtree out of view can be skipped.

## Kinds for a link

A link rule says what a lens does with the lens its link points to, the
target. A link without a rule is not drawn, and a link that is not set draws
nothing.

| kind | what happens to the target |
|---|---|
| `wrap-self` | its pre just before the lens's draw, its post just after it, so it applies to the draw only. The textures of `Board` and `WSSeed`, the font of `Text`. |
| `wrap-all` | its pre after the lens's own pre, its post before the lens's own post, so it applies to the draw and to the children. The lamps of `Scene`. |
| `draw-here` | drawn whole, with its own program, among the children. |
| `draw-elements` | the target is a list, and each of its elements is drawn whole among the children. The list itself is not drawn. The balls of `SolarSystem`. |
| `instance` | drawn as if it were the lens: its draw at the lens's draw, its elements among the lens's children, and its links that have rules work as the lens's own. Its own pre and post are not in the program; ZNodeLink's pre and post run the target's name push and triangulation in its place, so the instance draws in the link's frame. The lens of `ZNodeLink`. |

All together, a lens with the default kind draws in this order:

1. its own pre;
2. the pres of its `wrap-all` links;
3. the pres of its `wrap-self` links;
4. its draw;
5. the posts of its `wrap-self` links;
6. its children: the targets of its `draw-here`, `draw-elements` and
   `instance` links, then its own elements;
7. the posts of its `wrap-all` links;
8. its own post.

`children-first` moves the children before the `wrap-self` pres. Links are
taken in the order they are declared, the links of the base classes first.

## Inheritance and names

A class rule applies to the subclasses too, and the rule of the nearest class
up the parent chain wins. Alice's `RecTrackRS` is a mod because its parent
`PRSBase` is.

A link belongs to the class that declares it, and so does its rule. The left
side can name the link through a subclass, but the rule still applies to the
link in every class that has it: `Sub.Texture`, where `Texture` is declared in
`Base`, is the same rule as `Base.Texture`. Two rules that give one class or
one link different kinds are an error, also when they are in different
libsets.

The names are looked up in the glass catalog when the libset is set up,
when its renderer library is initialised. A rules file can name the glasses
of its own libset and of the libsets it requires. An unknown glass, link or
kind, or a link kind on `.self` and the other way round, fails the load of
the libset with an error that gives the libset, the line and its text:

    GledNS::RegisterRnrRules Alice/GL rules, line 3: unknown kind 'mood' in 'MCTrackRnrStyle.self': 'MCTrackRnrStyle.self = mood'

## The flags of a ZNode

The rules are per class. Every `ZNode` also has four flags that change its
own program:

- `RnrSelf` off leaves out its draw. Its pre, post and children stay.
- `RnrElements` off leaves out its own elements. The lenses its links draw
  among the children stay.
- `ModSelf` and `ModElements` apply the mod linked as its `RnrMod`, with its
  pre and post, to the lens's draw, to its children, or to both.

A change of a flag or of `RnrMod` rebuilds the program of the lens.

## Adding ops in a renderer

A renderer that needs more than the rules overrides
`A_Rnr::CreateRnrScheme(RnrDriver*, RnrScheme*)`. It calls its parent's
first, which fills the scheme from the rules and the flags, and then adds
ops of its own with `RnrScheme::Add(level, rnr, kind)`. The kind is
`RnrOp::K_PreDraw`, `K_Draw`, `K_PostDraw` or `K_Call`, which runs the whole
program of the other lens. The ops run level by level, and on one level in
the order they were added. The rules use these levels:

| level | ops |
|---|---|
| 2 | own pre |
| 3 | `wrap-all` pres; the children of a `children-first` lens |
| 4 | `wrap-self` pres, then the draw |
| 5 | `wrap-self` posts and the children |
| 6 | `wrap-all` posts, then own post |

On one level, the ops of the links of an `instance` target come first, then
those of the `RnrMod`, then those of the links in the order they are
declared, and the lens's own come last. Levels 1 and 7 are free.

Each lens the override reads must be added with `RnrScheme::AddDep(img)`, so
that a change of it rebuilds the program. `TringuRep_GL_Rnr` in Var1 is the
example: it adds the lists of its `Tringula` as calls on level 4, after the
terrain's draw, and depends on the `Tringula`.

`GLED_RNR_TRACE` writes the order that was drawn, frame by frame, and
`GLED_RNR_CHECK=1` checks the programs; see `gled-build/test/README.md`.
