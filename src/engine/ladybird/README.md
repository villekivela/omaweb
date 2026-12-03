# Ladybird adapter

The Ladybird adapter belongs to a separately configured build, `OMAWEB_BUILD_LADYBIRD`, and never
enters the default Qt dependency graph. It is `EngineView.qml` and `LadybirdPage` over a
`PageBackend`, which the bridge in `bridge/` implements inside Ladybird's own tree
([ADR 0074](../../../docs/adr/0074-drive-ladybird-through-a-bridge-built-in-its-tree.md)).
`ladybirdCapabilities()` reports navigation, a persistent profile and renderer recovery, and every
other capability is off until the adapter passes the engine contract for it.

Pages are drawn through a Qt Quick texture: the GPU frame is imported from its dma-buf by
`DmaBufTexturePool`, and a frame painted on the CPU is drawn as an image. The upstream
helper-process sandbox is Ladybird's and is not touched.

The build is from source only: `packaging/ladybird/PKGBUILD` is the recipe for the engine package
(Ladybird at the pinned tag with the bridge added) and the browser package, and `makepkg` builds
both. The packages are not published yet, and the install script does not offer them. When they are,
they are built by hand and published through the `Publish the engine` workflow, for `x86_64` only,
as [the development guide](../../../docs/development.md) describes.

The tests that need no Ladybird run with the `ladybird` preset and a fake `PageBackend`
(`tst_ladybirdengineview.cpp`). The tests that drive the real Hub and WebContent
(`tst_ladybirdbridge.cpp`) are built inside Ladybird's tree with the bridge, as the package does:
`cmake --build <ladybird build> --target omaweb_ladybird_bridge_tests`.

The engine contract requires a page the shell has stopped for want of a reader to keep its document
and everything it holds, so clearing the decision continues the page rather than loading it again.
An adapter that cannot stop a page keeps running it, and answers for nothing else.

The engine contract has a `PageDarkening` capability for a page drawn dark by the engine when the
shell sets `darkenPage`. The Qt engine reports it. Ladybird has no such setting, so its capabilities
lack it, `darkenPage` is ignored, Settings says "This engine cannot darken a page" beside the switch
and Site information offers no row for a site.

To gain it, LibWeb needs a hook at paint time, where the Qt engine darkens, rather than a style
rewrite, so a page's computed styles and `prefers-color-scheme` keep reading what the page wrote.
The hook has to:

- Hand each colour to one function with the role it is painted in: background, text, border, SVG
  fill or stroke, selection, or gradient stop. The Qt engine maps a colour differently for each
  role, toward a ground colour and a text colour the shell names, so a white ground and white text
  land in different places.
- Give text the colour behind it, so text can be held at 4.5:1 against it.
- Leave images alone, or classify them, and leave a canvas as drawn.
- Turn on and off per page, and take a change of the two colours on a page already showing, without
  a reload, as `darkenPage` and the Browser theme change.
- Paint from the first frame of a document, so a darkened page shows no white while it loads.
