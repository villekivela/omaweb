# Drive Ladybird through a bridge built in its tree

Refines [0073](0073-keep-the-ladybird-variant-apart-from-the-qt-browser.md). The Ladybird adapter
talks to Ladybird's Hub through one shared library, `omaweb_ladybird_bridge`, that is compiled
inside Ladybird's own source tree. Omaweb links the bridge and nothing else of Ladybird's.

## What is decided

- **The bridge is built in Ladybird's tree.** `src/engine/ladybird/bridge` is added to Ladybird's
  `UI/Qt/CMakeLists.txt` by the package's `prepare()`, after Ladybird's own targets exist. It reuses
  `Ladybird::Application`, which starts the Hub and owns the Qt application, and
  `Ladybird::WebContentView`, which holds a page's state and frames.
- **Its interface is Qt types only.** `PageBackend` carries a page's address, title, loading state,
  history flags, render process and frames, and signals a dead WebContent. Ladybird's headers,
  allocator and `-fno-exceptions` stay on the Ladybird side of the library, and Omaweb's flags stay
  on the other.
- **Frames are GPU buffers.** Where Ladybird paints on the GPU, the bridge hands over the frame's
  dma-buf and `DmaBufTexturePool` imports it as an OpenGL texture the pool owns, with no copy
  through the CPU. Otherwise the frame is an image.
- **The view is the same code over any backend.** `EngineView.qml` and `LadybirdPage` hold the
  contract and the state, so a test drives them with a fake `PageBackend` and the engine contract
  holds without Ladybird built.
- **A killed WebContent is the engine's to survive.** The bridge reports it as `crashed`, the view
  as `rendererFailed`, and the shell shows its crashed-page state. Ladybird's Hub starts a new
  WebContent of its own accord, so the page can come back before the reader reloads it, and the
  Space's profile and Omaweb are untouched either way.

## What it costs

- Omaweb's Ladybird code depends on Ladybird's `UI/Qt` internals at the pinned tag, and a new tag
  means checking the bridge against it. For an experimental, pinned variant that is the price of not
  writing a second Hub client of about two thousand lines.
- The Hub owns one profile per process, and it is the variant's own: Omaweb starts Ladybird with
  `--profile-path` set to `Omaweb/Omaweb-Ladybird/engine-profile` under the data home. Left to
  itself Ladybird would use stock Ladybird's `Ladybird/Profiles/developer`, share its bookmarks and
  history, and hand its pages to a stock Ladybird that is running and exit. No Space's profile
  directory is Ladybird's profile, so Private windows are off and every Space's pages share that one
  until the bridge starts a Hub for each.
- Ladybird's page painting is its own. A page that animates while it blurs and scrolls draws at
  about 12 frames per second on the GPU and 8 on the CPU, and a stall of about 250 ms appears in the
  engine's own frame cadence with no texture import in the path. Omaweb records the numbers and does
  not hide them.

## What stays off

Every capability but navigation, a persistent profile and renderer recovery stays off until the
adapter passes the engine contract for it, as 0073 says.
