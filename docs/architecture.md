# Omaweb architecture

## Build variants

`omaweb-qt` is the default development and current daily-driver variant. `omaweb-ladybird` is
configured and built separately against a pinned Ladybird revision. Ladybird never enters the
default Qt configure or compile graph: `OMAWEB_BUILD_LADYBIRD` is off, only the `ladybird` preset
turns it on, and `omaweb-ladybird-isolated` checks both. The Ladybird variant keeps its own data
root and config root, so the two browsers never write the same files
([ADR 0073](adr/0073-keep-the-ladybird-variant-apart-from-the-qt-browser.md)).

The variants share core state, persistence, QML, themes, platform code, and engine-contract tests.
Engine-specific headers stay inside adapter targets. Live tabs do not migrate between engines, and
each Space keeps separate engine-managed login state.

## Targets

- `omaweb-core` owns Spaces, tabs, sessions, commands, persistence policy, history, permissions,
  downloads, and errors.
- `omaweb-ui` contains shared QML and read-only UI-facing state, and drives the vendored kit's
  `qs.Commons` colour and type singletons from the theme palette.
- `omaweb-engine-api` defines navigation, lifecycle, input, content-blocking, accessibility, and
  Developer-tools capabilities.
- `omaweb-engine-qt` supplies the default engine view without leaking QtWebEngine imports into
  shared QML.
- `omaweb-engine-ladybird` is an optional build outside the default graph: the Ladybird engine view
  over a `PageBackend`, and the bridge library that implements it inside Ladybird's tree
  ([ADR 0074](adr/0074-drive-ladybird-through-a-bridge-built-in-its-tree.md)).
- `omaweb-quickshell-shim` registers the `Quickshell`, `Quickshell.Hyprland`, `Quickshell.Io` and
  `Quickshell.Services.Pipewire` QML types the vendored Omarchy component kit imports, and shadows
  the real Quickshell an Omarchy host installs into Qt's qml directory.
- `omaweb-platform` contains the small window-system services the browser cannot supply itself:
  window integrations, the desktop's print dialog and notification centre, and what the operating
  system says one process holds.
- `modules/*` contains independently compiled first-party Feature modules.
- `omaweb-sync` contains the provider-neutral encrypted-record and git reconciliation core;
  `omaweb-sync-plugin` adapts it to the running browser; and `omaweb-sync-askpass` passes an access
  token to git through a single inherited descriptor.
- `omaweb-ui-lab` loads the shared QML against fake browser state and a mock engine.

QML renders read-only snapshots and submits commands. It does not mutate durable browser state
directly.

## Storage

One global SQLite database records application state and the Space list. Each Space owns a directory
containing its browser database and separate Qt and Ladybird engine-profile directories. Versioned
JSON stores settings, keybindings, and themes.

Structural state commits transactionally. High-frequency presentation state saves on a short
debounce. Engine caches and compiled blocker data are disposable and never enter Sync.

Sync has two adapters around one record model. A forge adapter authorizes an identity and provisions
the private repository; a git adapter reconciles its files. One lifecycle owner sits between them
and the browser: it runs the connection steps and the consent pages they need, keeps the secrets,
the avatar, the recovery key and the marker that remembers the connection across restarts, and hands
a reconciliation the session it needs. Reconciliation asks for that session and knows nothing else
about the account.

The provider brings its own words. Its display name, the identifier the marker records, the
repository name it wants, the commit identity it accepts, the status of each connection step, and
every sentence a person reads about it come from the provider itself. Nothing outside a provider
implementation spells a provider's name, so a second provider needs no change beyond its own file
and the one line that chooses which provider to build. Before a provider is loaded the Sync pane
words itself neutrally, because there is no provider yet to ask. The core launcher knows only the
versioned Feature-module contract and loads the Linux plugin after explicit connection or an enabled
marker. That contract carries one provider-neutral browser-state exchange rather than handing core
modules to Sync individually. The exchange can expose only persistent non-secret browser state and
the active selection metadata needed to preserve the local view. The Sync module owns the positive
Sync projection, compares its fingerprints after coarse change hints, and ignores that selection
without depending on model roles.

One reconciliation is one transaction with two phases. The first settles the remote on a worker
thread; the second puts the merged result into local state on the shell thread. Each phase is handed
the SQLite connection belonging to its own thread, and what the first phase learned about the remote
reaches the second through the transaction rather than through flags its caller carries. The caller
declares only what the pass is for: an ordinary reconciliation, or the adopting pass that lets a
repository which already holds state decide. A phase that stops reports a code, so a rejected
recovery key pauses Sync and every other failure waits for the next pass, without reading the
message text.

The second phase checks the Sync projection generation captured before the worker started. A newer
generation defers the apply to the next pass, so the completed worker cannot overwrite a newer edit.
Local state is in step with the checkout only while it matches the tree the last apply recorded, so
a deferred merge, or a record local state held back such as the active tab, is applied by a later
pass however many quiet passes come in between. The exchange refreshes only browser state,
keybindings, or filter subscriptions whose persisted projection changed.

A Private window is given a store that records none of this. Which store a window holds is where "a
Private window writes nothing down" is decided, rather than a test beside each write. That store
keeps two things in memory: the Site permissions its session has agreed to, which go when the last
Private window closes ([ADR 0035](adr/0035-keep-the-private-browsing-rule-in-the-session-store.md)),
and the favicons the window's pages showed. Each Private window is given a store of its own over the
session's permissions, so its favicons go when it closes
([ADR 0055](adr/0055-keep-favicons-in-the-space-that-loaded-them.md)).

What a Private window may do is the set of capabilities the window holds, built once from its kind
rather than tested wherever an action could be refused: no Spaces, no Pinned tabs, no History
search, and nothing to clear ([ADR 0036](adr/0036-name-what-a-window-may-do.md)). Whether a window
is private stays a separate fact from what it is entitled to do.

A Space keeps its 5,000 most recent visits. The bound is restored as visits arrive, once every 256
of them, so a session that never restarts stays inside the bound plus one batch rather than growing
until the Space database is next opened. The cleanup finds the oldest visit worth keeping through
the recency index and deletes below it, naming that visit by id as well as by timestamp because a
redirect chain lands several visits in one millisecond.

The SQLite store runs on a thread of its own, with its connections opened and closed there. The
writes a session makes as it runs, the visit record, the favicon record, the coalesced tab write and
the closed-tab write, are queued to it and answered as taken, so the interface never waits on the
disk for them; the store names them `record`. Every other call, the `save` writes, the deletes and
the reads, runs on the store thread while the interface waits for its answer, which is what a Space
switch, move or delete needs before it goes on. The thread takes calls in the order they were made,
so a call sees every queued write made before it, and closing the store at quit lands whatever is
still queued. A Private window's store keeps nothing and has no thread.

## Stored favicons

A Space's database keeps the favicon each page showed, keyed by address with the page's origin
beside it, and the newest icon for an address replaces the older one. The icon is read through the
same path the favicon tint samples one, from the image provider the web engine already filled, and
is stored as a PNG of at most 64 pixels. An icon whose page has no History left and that no tab
shows is dropped when History is trimmed, so the icons stay bounded by the History that names them.
Deleting History deletes the icons of the pages it names, except one a tab in the Space's sidebar
still shows; the pending tab write lands first so the sidebar the store reads is the one on screen.

The engine keeps a favicon database of its own in each Engine profile, and Omaweb removes it from
every Space at startup, before any profile is built. An icon that follows the colour scheme is then
drawn under the scheme of the run that shows it rather than the one that first met it. A theme that
changes while Omaweb runs has the engine draw the icon of each page on show again, and every other
page's on its next visit ([ADR 0065](adr/0065-draw-favicons-afresh-in-each-run.md)).

The interface draws a stored icon from an `image://omaweb-favicon/<window>/<Space>/<page>` address,
answered by an asynchronous image provider. The window part names the controller whose store
answers, so an address never reaches another window's store, and a Private window's never reaches a
Space's. The provider's question is carried to the window's thread and asked of its store, which for
a Space posts it to the store thread and answers from there, so neither the interface thread nor the
image loader waits on the disk. A tab whose page has not reported an icon carries that address in
its icon role, and an Omnibar history or keyword row falls back to it behind an open tab's icon. The
tile draws the host code while the image is still loading, and keeps it when nothing is stored,
which the provider answers as one transparent pixel rather than an error the image would log for
every tab that asked. Nothing in this path makes a network request.

## History search

The Omnibar searches a Space's history on the store's thread, behind the session's queued writes and
through SQLite connections of its own that the thread opens and closes: the query scans and groups
every matching visit, which is work the interface cannot do between keystrokes, and a search asked
after a visit was recorded sees that visit. One search runs and one waits, so typing faster than the
store answers replaces the waiting request instead of queueing another.

Each request carries a generation and the Space it was asked about. The core drops an answer whose
generation is behind, whose Space is no longer the active one, or whose history was deleted while it
ran, so a stale answer never replaces the rows the reader is looking at. A Private window has no
history to search and is answered with none.

## Content blocker

The Qt adapter calls a separately built `adblock-rust` shared library through a narrow C interface.
Its version matches the pinned Ladybird revision. Ladybird uses its internal copy. Both adapters run
the same conformance fixtures.

Request matching uses an immutable in-memory snapshot. A subscription update leaves the interface
thread only its disk writes and putting the new matcher in force:

- The list is fetched on the content blocker's network thread. The first secure request there loads
  the system's certificates, and the reply's data is worked through there.
- The refresh thread checks the list, then the interface thread stores it. The refresh thread reads
  every enabled list and compiles the matcher, one compile at a time in the order asked for, and
  skips one a newer one has replaced. Several compiles at once took the cores the interface thread
  draws on (#613). The list is stored where the settings are saved, because a list's disk sync on
  another thread made the settings' sync on the interface thread wait for it.
- A change the reader makes, such as their own rules or a list switched on or off, compiles on a
  thread of its own, one compile at a time, so it never waits behind a refresh.
- The interface thread atomically replaces the pointer to the active matcher. Until then the old
  matcher decides every request; afterwards the new one does. The matcher it replaces is released on
  the refresh thread. When the newest compile produces nothing, the old matcher stays in force and
  each list waiting on it is marked failed.

## Tab lifecycle

Order, pinning, duplication and the sweeping closes are core commands: the row asks for a step or a
destination and the core decides what is reachable, because a tab moves within its own section and
only the core knows where that section ends. An arrangement the reader made is written through at
once rather than waiting in the coalescing window a page's own title reports use.

Each Space keeps its own most recent closes in its own database, newest first, bounded so the stack
does not become a second history. A record holds what the session holds about a tab, its address,
title, pinning, zoom and muting, and never the page: reopening loads the address again in a new tab.
A Private session keeps the same stack in memory and writes none of it down.

Putting a Space away stops its pages rather than taking them: every engine the Space holds is
frozen, and selecting the Space again finds each page where it was. What an away Space costs is a
renderer per tab the reader actually opened in it, because a tab of a restored Space that has never
been selected has no engine to keep. The core still names two tabs at the moment of suspension, a
Pinned tab the reader marked Keep active and the tab an inspector is attached to, but that names
which pages are identified, listed with their cost, and started again in a Space that has never been
selected, rather than which ones exist. The engine host is told which tabs those are, because the
answer is only knowable while that Space is still the active one. Retained tabs come back after the
visible Space rather than with it, because the reader is waiting for the page in front of them, and
a Pinned tab marked Keep active is started even in a Space that has never been selected, which is
what a restart, or a session that outlived a crash, has to restore. Every retained tab is listed in
settings with the Space it belongs to, why it is running, and the resident memory its renderer
actually holds, asked of the operating system rather than estimated.

Whether a page exists is separate from whether it runs. A page the reader cannot see is frozen: it
keeps its document, its process and everything it holds, and stops its timers, animations and
script, so selecting the tab continues the page rather than loading it again. The engine host
decides this for every engine it owns, from one rule, so a background tab of the visible Space and
every page of a Space that is away are answered the same way. Three hidden pages are exempt: the tab
an inspector is attached to, a tab making sound, and a Pinned tab marked Keep active, which is the
reader asking for a page that goes on running while they are elsewhere. The first two stop being
exempt as soon as the reason does, and the third when the setting is taken away.

A split is what makes the rule show two pages at once. The core holds it as two tabs of one Space
naming each other, side by side in the tab model with the left one first and one of them focused,
and answers the split on show, the active tab's, as its left and right tab and the tab beside. The
engine host draws both engines, each in its pane of the same host, and routes every command for "the
page on show" to the active engine as before; the tab beside is visible, so the freeze rule runs it
without a new case, and it stops with the Space like any other page. The pairing is written with the
Space's tabs and read back on every load, where anything that does not add up to a whole split is
read as ordinary tabs; the Sync projection never carries it.

A tab holding the camera, a microphone or the screen is not named in that rule and does not need to
be. The engine refuses to freeze a page that is capturing and says so by recommending Active for a
view that is hidden, and the Qt adapter applies the shell's decision against that recommendation
rather than commanding a state the engine may refuse. Qt reports capture as a permission a page
asked for and never as a state a page is in, so Omaweb could not write this exemption itself; it is
an engine fact the browser relies on, and `tests/engine/tst_qtenginecontract.cpp` pins it.

## Downloads

`Downloads` is a list model in `omaweb-core`, held one per window by `BrowserController` and exposed
to QML as a property on it. It holds the window's running downloads and the Download records its
Space kept in one list, with a role saying which, and it publishes the Download activity the footer
mark reports. Callers bind to it; nothing refreshes it
([ADR 0042](adr/0042-own-a-windows-downloads-in-core.md)).

`DownloadPolicy` classifies a download from its proposed filename. It uses the declared media type
only when the filename is inconclusive. Both values are untrusted. `Downloads` combines the file
type, the reader's prior decision for the origin, and the destination directory into a Download
disposition. It asks the window what an origin has been allowed through a small `DownloadHost`
interface, and the disposition crosses into QML as the enum rather than as a name.

The engine requires a synchronous decision and cannot pause a download while a prompt is open. For a
Held download, the adapter cancels the request before it writes any bytes and keeps the pointer to
the live engine object; `Downloads` queues only the adapter's token, so the queue spans a window's
engine profiles and presents one question at a time. If the reader accepts, the page requests the
file again. The policy runs again so confirmation does not also authorize overwriting an existing
file. A filename collision opens the native save dialog.

`omaweb-platform` records the source address in the finished file's metadata and removes execute
permissions. The download directory is global reader configuration, not Space data. All windows use
it, and Private windows cannot change it.

A row's identity is the list's own, because a Private window records nothing and its downloads have
no record id. Cancelling and retrying go back out through QML: `Downloads` names the download
namespace its runtime ID begins with, and the window keeps one table from that namespace to the
engine profile.

## Developer tools

Core exposes one Open developer tools command. An adapter with an inspector attaches it to one tab
and reports that capability; an adapter without one leaves the command unavailable. The Qt adapter
hosts the bundled Chromium DevTools frontend in a second `WebEngineView` docked beside the inspected
page. Omaweb does not expose Chromium's debugging protocol during ordinary browsing.

An inspected tab stays active when another Space is selected because Qt requires both the inspected
page and its Developer-tools view to remain active. Closing Developer tools releases that exception.
Moving the tab to another Space closes Developer tools before the engine profile changes.

The frontend is themed by naming its own CSS custom properties again on the page it is drawn on, so
Omaweb ships no patched frontend and speaks no debugging protocol to it. Chromium themes it through
the tonal ramp its browser UI theme serves at `devtools://theme/colors.css`, and every one of the
frontend's design tokens is a tone of that ramp, so the Qt adapter names the ramp as well as the
tokens it is sure about. The theme palette carries a `syntax` section for the colours code is read
in, and the frontend's interface takes the theme's type family.

Which construct is drawn in which of those colours is one decision, made where a desktop's colours
become a palette: `integrations/omarchy/omaweb.json.tpl` for a desktop that renders the theme, and
`SYNTAX_SLOTS` in `scripts/import_terminal_theme.py` for a palette imported from a terminal. Both
land where an editor rendering the same theme lands rather than where the slot names suggest — a
tag's name sits in the magenta family with the keywords and an attribute's name in the cyan family
with the types, each pair taking the two strengths of its family rather than one colour; a plain
identifier is body text rather than a hue at all; and red stays out of code, because it carries
"this failed" everywhere else in the interface. Neither names a comment or a punctuation colour:
those are the theme's own text turned down, and `ThemeController` derives both for every theme it
loads, because a desktop palette has one quiet colour to give and a theme asked for both draws every
bracket as dim as an aside. A named colour too dark to read against the surfaces code is drawn on
keeps its hue and gives up only the lightness that made it unreadable. The frontend's DOM tree draws
a tag's brackets and its name in one token, so the adapter also wraps the frontend's `attachShadow`
before its scripts run and adopts one stylesheet into every shadow tree it opens; that is the only
place a rule, rather than a token, is needed.

Remote debugging exists only behind the `--remote-debugging[=port]` launch option. Omaweb binds it
to loopback, refuses to start when a Chromium debugging switch reaches the engine through the
command line or the environment, and takes Private windows away from that session.

## Agent socket

An Agent reaches the browser through one Unix socket, `$XDG_RUNTIME_DIR/omaweb/control.sock`, or the
same name under `$TMPDIR` on macOS ([ADR 0051](adr/0051-hand-the-browser-to-an-agent.md)). The
socket has mode 0600 in a directory only its user can enter, and anything running as that user can
open it. It carries one JSON object per line each way. `ControlSocket` owns the transport and
`AgentControl` decides every answer, so the rules are tested without a socket.

A request's verb decides what it may do, never its connection's name. `spaces`, `tabs`, `open`,
`close`, `space`, `focus`, `commands` and `run` are browser commands and always answer. `space new`
and `space delete` wait for Allow agents, which is off until the reader turns it on and is kept in
`agents.json`, apart from `settings.json` so that copying the settings to another machine does not
let Agents in there ([ADR 0061](adr/0061-keep-the-readers-settings-in-one-file.md)). `AgentControl`
watches that file, and its directory because a write replaces the file, so turning the setting off
in a running browser clears every connection's current tab at once.

`open` into an existing tab takes a tab an Agent opened in this run, or an ordinary tab of an Agent
Space or a granted Space while Allow agents is on. `close` takes a tab an Agent opened, or an
ordinary tab of an Agent Space: a Space grant lets an Agent use the reader's tabs, not close them.
The set of tabs an Agent opened is held in memory and starts empty at each launch, so after a
restart only an Agent Space's tabs are the Agents' to close. `open` also refuses a Pinned tab, whose
address is the reader's in every Space, and any scheme but `http`, `https`, `file` and `about`.

The name picks the connection's state, so the CLI keeps its current tab across the separate
processes it runs as. The browser keeps at most 256 of these states and drops the one used longest
ago. A name also records which connection created each Agent Space, and `space delete` refuses
another name's. That guards against one Agent removing another's work by mistake, and nothing more,
because any process can give any name.

Only `space` and `focus` put another Space or tab on show, and only when asked to by name, as a
keybind does. `focus` leaves the window where it is, so an Agent that selects a tab does not pull
Omaweb in front of the reader. `focus --raise` also brings the window forward, which is what a
launcher that runs it from another window asks for. `tabs --all` lists every Space's tabs in one
answer, each with its Space's id and name. `tabs --pick` is the CLI's own: it asks for that list,
offers it to Omarchy 4's `omarchy-menu-select` and runs `focus --raise` on the tab chosen, so the
browser sees two ordinary requests. `open` and the page verbs never do. A tab opened or changed in a
Space not on show is written to that Space's store, and the frozen page the window still holds for
it is dropped, so the Space shows the new address when it comes back. A tab is looked for in the
Space where the connection last saw it before any other Space's store is read.

`commands` and `run` reach the command registry, which lives in `BrowserCommands.qml`.
`AgentControl.publicCommands` is the list a script may run: every command but `private-window` and
the four screenshots, which read the page and so are `shot`, behind Allow agents. The core refuses a
command outside it by name before the window hears of it. The rest goes out as `commandRequested`,
which only the ordinary window listens to, and the window answers from `available` before the signal
returns. A command added to the registry is not public until it is added to the list, and a test
fails until one or the other is decided.

`:ask` goes the other way: the reader starts their own agent from the browser
([ADR 0058](adr/0058-start-the-readers-agent-on-request.md)). `AgentControl.askAgent` splits the
agent command kept in `agents.json` with `QProcess::splitCommand` and starts `xdg-terminal-exec`
detached with it, adding one argument that names the tab and carries the reader's words. Nothing
passes through a shell. It refuses while Allow agents is off, and for a tab its window does not
hold, so a Private window's tab is never handed over. `ask` is kept out of `publicCommands`, so an
Agent cannot start another one through `run`. The agent then connects over the socket as any Agent
does.

The Agent Space label lives in its own `agent_spaces` table rather than on the Space record, and a
Space grant in `space_grants` beside it. Sync copies Space records, so it never sees either, and
deleting a Space deletes its label and its grant with it. `AgentControl` is handed the ordinary
window's controller only, and refuses every verb if given a Private window's.

`space new --temporary` makes an Agent Space that lasts as long as the socket connection that asked
for it. The label says so in the store, and the Space is deleted with its whole directory, the
Engine profile, history and site data, and with the records of what was downloaded in it, when that
connection closes, when the reader quits, or when the next browser starts after one that crashed.
Files downloaded in the Space are not deleted with it; they stay where the reader keeps downloads.
The engine still writes into the Engine profile while releasing it, after the directory is gone, so
the store keeps the pending deletion and the next start removes whatever grew back. The deletion at
start runs before the shell loads, and only in the browser that got the socket: a second process on
the same data finds the socket answered and leaves the running browser's Spaces alone, at start and
at exit. Taking a temporary Space over makes it an ordinary Space, and Sync never captures one, or
the selection of one on show, so no copy outlives it on another machine. The CLI is one process per
verb, so for a temporary Space it prints the id and holds its connection open until it is
interrupted, terminated or hung up on.

Stop on an Agent tab's row, or on the bar over an Agent's Auxiliary window, closes that Agent's
connection as if the Agent had quit. `AgentControl.stopAgent` refuses the page requests still out
for the connection's name, detaches every tab attached under that name, and asks `ControlSocket` to
close every socket that has asked under it. Each socket then closes as a disconnect does, so a
temporary Agent Space made over one of them is deleted as above. Allow agents and Space grants are
left as they are, and a request that was waiting on a grant prompt is refused once the reader
answers it.

The socket answers one line at a time. A line longer than 64 KiB is answered as too long and the
connection is closed, rather than cut and read on from the middle. A client that leaves 4 MiB of
answers unread is dropped. At start, a socket another browser answers on is left alone, a stale one
is replaced, and a path that is not a socket at all is never touched.

### Page verbs

`look`, `read`, `do`, `shot` and `eval` work on the connection's current tab, or the tab `--tab`
names, and wait for Allow agents. That tab must be one of an Agent Space's or of a granted Space,
whoever opened it, Pinned tabs included: a page verb reads and acts as its Space's identity, with
that Space's cookies and logins, so a tab an Agent opened in one of the reader's other Spaces is
still the reader's page, and opening one there does not make it an Agent tab.

The first page verb, `console` or `open` into one of the reader's tabs that reaches a Space which is
neither waits for the reader. `AgentControl` publishes the Space and the connection's name as
`grantRequest`, and the ordinary window shows it in the page prompt bar over whatever page is on
show, with Allow and Deny. The bar takes no keyboard focus, since it can come while the reader is
typing into that page. Everyone who asks for the same Space meanwhile waits on the one prompt, and
other Spaces wait their turn behind it. Allow keeps the grant and runs each waiting request again
from the start; Deny answers them `denied`, and the connections denied are not asked about that
Space again in this run, so a denied Agent cannot put the bar back over the page. A Space nobody
answers for within a minute is answered `undecided`, and its prompt goes, as it does when the Space
is deleted. A Space waiting behind another's prompt counts its minute from when it was asked for, so
the call waits no longer than a minute whatever else is asked. The CLI waits that minute on top of
the page's own time. A `do` with an upload outside an Agent Space is refused before the reader is
asked, since no answer would let it through.

Settings lists the granted Spaces under agents, beside Allow agents, each with Revoke.
`AgentControl.revokeGrant` detaches every Agent tab of the Space at once, refuses what was asked of
its pages as `revoked` and tells only those pages to stop through `pageRequestsCancelledIn`. Each
connection that was using the Space is answered `revoked` on its next call, whatever it asks, and
reaching the Space again asks the reader again. Turning Allow agents off withdraws the prompt and
keeps the grants.

`AgentControl` checks what a verb may reach and what it asks for, then hands the request to the
interface through `pageRequested` and answers the socket when `answerPage` brings the page's answer
back. A page that takes longer than a minute, two for a whole-page screenshot, or than a batch's own
steps allow, is answered as timed out. Turning Allow agents off refuses every request still out and
tells the pages to stop: a batch sends nothing more to its page after the step under way, and
nothing comes back. The socket reads a connection's next line only once the one before it has its
answer, so answers come back in the order they were asked.

The page area hands each request to the tab's engine adapter, which answers it through
`agentVerbAnswered`. The verbs are Omaweb's, so the adapter contract names them and each engine
answers them its own way. The Qt adapter runs `agent-page.js` in the application world, where the
page's own script cannot see it, and installs it again in every document it finds without one.

- `look` answers the title, the address, an outline of headings and text capped at 6,000 characters,
  and up to 200 interactive targets on screen with labels, counting those above, below, and on
  screen past the 200. `--all` takes the whole page. A label is a number that names its element for
  as long as the document lives. The adapter hands the page the next number it has not given out in
  this tab, and the page area keeps that number for the tab and gives it to a view built again for
  it, so a label from a document that has gone never names an element of a later one.
- `read` answers the page, or the part a selector names, as Markdown.
- `do` runs a batch of `click`, `fill`, `press`, `select`, `scroll`, `back` and `wait` steps. After
  each, it waits until a navigation the step started has committed and the document has not changed
  for 300 ms, for at most 10 s; `--settle` and `--timeout` change both. A step that runs out of time
  while the page is still changing is answered as not settled rather than failed. The batch stops at
  the first step that fails and answers with a fresh `look` either way. While the reader's keyboard
  focus is in the tab, `do` answers that the reader is using it.
- `shot` writes a PNG in `shots/` beside the socket, a directory only its user can enter, under a
  name of its own or the bare `.png` file name the Agent gives. A name that is a path or another
  kind of file is refused, and so is one already taken. The file is made with mode 0600 before the
  page is drawn into it and removed again if the page does not draw into it, and the directory keeps
  the 50 newest screenshots of the last day. It is `grabToImage` of the view, which answers only
  while Omaweb's window is drawing, so a shot that gets no frame within 5 s says the window is not
  on screen.
- `eval` answers the JSON value of an expression run in the application world, waiting up to 30 s
  for a promise. With `mainWorld` it runs in the page's own world instead, through the session
  `network` reads, and the core lets it through in an Agent Space only.

`console` follows the same rules, Allow agents and a tab an Agent may use, but no page answers it.
The adapter reports each line a page writes to its console through `pageConsoleMessage`, with its
level, source, line and the document that wrote it, after it has read its own markers and the
reports Omaweb's scripts send it, which never leave the adapter. The page area passes a line on to
`AgentControl` only for an Agent tab, and `AgentConsole` keeps a tab's lines for the document on
show: a new document starts the tab's buffer again. The page area also reports each document as it
starts, so one that writes nothing does not answer with the last one's lines. The page area names
each document by its engine as well as by the engine's own count, since a tab whose page is built
again, as one in a Space not on show is when it is given an address, counts its documents from the
start. A tab keeps its newest 500 lines, each cut to 2,000 characters, in memory only, and loses
them when it stops being an Agent tab or Allow agents goes off. Every kept line is numbered, and an
answer's cursor is the newest number the tab holds at any level, so `--since` with it answers only
what was logged after, and says so when the buffer had to drop lines newer than that. A tab becomes
an Agent tab when an Agent opens its address or reads its console, so what a page says before then
is not kept.

`network` and `request` follow the same rules, and an adapter owes them two things, behind the
`AgentNetwork` capability. It raises `pageNetworkRequest` with a report of each request a page held
by an Agent makes and of what follows it, under a key of its own and a document of its own count,
and it answers the `request` page verb with a body by the `body` reference its reports carried: the
body's first `limit` bytes as base64 and its whole `size`, or `too-large` for one the engine never
kept. The Qt adapter's `QtAgentNetwork` opens the engine patch's `QWebEngineDevToolsSession` on the
page while `agentOwned` is true, enables its Page domain, and the Network domain there and on each
child session `Target.setAutoAttach` brings for a cross-site frame. It asks auto-attach for frames
alone, since a service worker the page's session brings serves other tabs too and the session cannot
detach it. `QtNetworkEvents` follows a document's newest 1000 requests and reads the protocol's
events into reports: a document starts when the main frame requests one or shows one from the
back-forward cache, a redirect ends one hop and starts the next, the headers the network service
sent replace the page's, and a WebSocket is its handshake. The session ends, and the engine drops
the bodies it kept for it, when `agentOwned` goes false or the view goes. A Qt engine without the
patch, the UI lab's mock and Ladybird have no session: they report the capability off and never
raise the signal, and the core answers both verbs `unsupported`. The build reads which from the
engine's headers, as it does for the other patches.

The same session answers `eval --main-world`. The core refuses it `unsupported` without the
capability and `refused` outside an Agent Space, before any page or the reader is asked, since no
Space grant would let it through. `QtAgentNetwork` sends `Runtime.evaluate` with no context, which
is the main frame's main world, awaiting the promise the expression comes to and returning it by
value. `QtNetworkEvents::evaluationSource` makes the value JSON and measures it in the page, as the
isolated world does, so an answer has the same shape and the same size limit in either world, and a
value over the limit never crosses the session. A dialog the page shows answers the expression at
once, and the session ending answers it `failed`.

The page area passes a report on only for an Agent tab, naming its document by the engine as the
console's lines are, and `AgentNetwork` keeps a tab's newest 500 requests for the document on show,
numbered as they begin, so `--since` answers the requests that began after the cursor and says when
the buffer dropped some. A tab's requests go when it stops being an Agent tab, when Allow agents
goes off and at once when it closes or moves to another Space. `request` answers headers from what
was kept, with the four credential headers redacted to a count outside an Agent Space. Its bodies
are asked of the page: the core first makes a new file, mode 0600, in the connection's own directory
under the reader's downloads, refuses what the page sent outside an Agent Space, and asks the page
for at most 10 MB, writing what comes back and saying when the body was cut. The activity log names
the request by its id.

Input is Qt events sent to the item QtWebEngine draws the page in, which a page sees as trusted
(#376). Keys go to whatever the page has focused, and `fill` focuses its field from the page, so
typing never moves Qt's focus. A press does: the delegate calls `forceActiveFocus()`. `QtAgentInput`
therefore sends the press and release, gives the previous item its focus back, and swallows every
delegate's focus events in between, all in one turn of the event loop. No page hears that focus
moved, but the window's own items do, so a click waits while the reader's focus is in Omaweb's
interface rather than in a page. A `select`'s option is chosen by script, since its popup is out of
the page's reach.

### Agent tabs

A tab an Agent opened or used a page verb on in the last five minutes is an Agent tab, and
`AgentControl.agentTabIds` lists them. The CLI is one process per verb, so no connection stays open
to say an Agent is still at work, and a tab left alone that long stops costing a rendered page until
the next verb. Closing the tab or turning Allow agents off ends it at once.

`AgentControl.agentActivity` reports each Agent tab's Space, the name of the connection that last
used it, its last act in words and whether one of its page verbs is in flight. The act is told from
what the verb did: a `do` batch reports its last step that succeeded, named by the element the page
reached, so a click reads as `clicked "Files changed"` rather than by its label. The sidebar, an
Agent's Auxiliary window and the footer draw their marks from it, and
`BrowserController.agentSpaceIds` names the Agent Spaces the reader has not taken over.

The page area keeps an Agent tab's engine running wherever its Space is. It builds one through the
tab's row in the Space on show, so the sidebar hears the page change, and as a retained tab's is in
a Space that is away. While the reader is not looking at it, the engine stays visible to QtWebEngine
at the page area's size, drawn at opacity 0 under the page on show, and is exempt from freezing. A
hidden view would draw no frames, throttle its timers and grab nothing. Where no page covers it, an
item under every page on show takes the reader's pointer first. Keeping an animating Agent tab
rendered costs about what the same page costs on show, and the window draws at its frame rate
(#376).

### Agent activity

`AgentControl` writes every verb it answers to `AgentActivityLog`, refused ones included, once the
answer is known: the time, the connection's name, the Space by id and by the name it had then, the
tab and its address, the verb, its target and `ok` or the refusal's code. The target is what the
verb named: the address `open` resolved to, a Space or a command. For `do` it is each step's action
and hint label, such as `fill 7, click 9`, and never the text a step filled, the option it chose,
the key it pressed, what it waited for, the text a dialog was answered with or the files an upload
gave, since any of those can be what the reader typed. A dialog step keeps `accept` or `dismiss`. A
step whose target is not a label keeps its action alone. `read` keeps no selector and `eval` no
source. Every address loses its query, fragment and credentials, where a form's values and a site's
tokens go, and an address `open` refused is not kept at all. A request that names no verb, or
reaches a Private window, is not written down.

The log is `agent-activity.jsonl` in the application data directory, mode 0600, one JSON object per
line. Opening it at start drops lines older than 7 days and writes the file again; while the browser
runs, a line added when the oldest has expired does the same. The log holds at most 100,000 lines,
dropping the oldest.

**Show agent activity** in the command scope opens `omaweb:agent-activity` in a new tab of the Space
on show. No engine loads that address. The page area draws `AgentActivityPage` over the tab instead,
newest first and filtered by Agent and by Space. It takes no pane of a split, the page verbs refuse
the tab even in an Agent Space, and a Private window has no such command.

### MCP server

`omaweb mcp` is a second front end on the same socket. `AgentMcp` maps each tool call to the request
the CLI would send, through the CLI's own step parser, and answers with the CLI's own text, so a
tool and its command answer alike. The protocol is answered in `answerAgentMcp`, which takes the
socket round trip as a function and is tested without one, and `serveAgentMcp` reads and writes it a
line at a time. `AgentMcpLink` holds the one connection the server keeps while it runs, which is
what lets a temporary Space last as long as the Agent's session. The browser answers a connection's
requests in order, so a request it has not answered in time leaves its answer owed, and the link
skips it when it arrives ahead of the next. When nothing answers on the socket, it starts the
browser as a detached process with none of its own streams, because its standard output is the MCP
channel. It starts one at most once without an answer, since a second launch of a browser that runs
with its socket closed only brings that browser forward.

## Everyday page commands

Find, zoom, reload, Reload bypassing cache, Stop loading, printing and site-requested fullscreen are
engine-view-contract operations, each with a capability beside it. A command whose capability an
adapter does not report is listed and unavailable, and running it reports the gap rather than doing
nothing.

Find belongs to a tab because it lives on that tab's adapter: the query and the match position are
the adapter's properties, so hiding the interface leaves both, and only a navigation clears the
matches. Zoom belongs to the tab in the other direction: the core owns the factor, writes it to the
session with the rest of the tab, and hands it to whichever adapter draws that tab. Zoom moves along
one fixed ladder rather than by a percentage, so both directions land on the same sizes and the ends
are bounded.

The adapter draws the Page scale times the tab's factor
([ADR 0067](adr/0067-scale-pages-by-the-desktops-text-scaling.md)). The tab's factor stays the tab's
own, and nothing about zoom is keyed by origin. `PageScale` in the core holds the reader's
`page-scale` over the Desktop text scaling, which `DesktopTextScaling` in `omaweb-platform` reads
from the settings portal and follows; the shell hands each adapter the product, held within
QtWebEngine's 25 to 500 percent, and hands it again whenever either changes. A page that answers for
no tab, a Glance's, a popup's or an Auxiliary window's, is drawn at the Page scale alone. The ladder
skips a rung whose product leaves that range, so zoom stops where the engine does.

Printing is split between the adapter, which renders the page to a PDF in an Omaweb-owned spool
directory, and `omaweb-platform`, which presents it in the desktop's own print dialog, including
that dialog's PDF destination, and removes the spooled file afterwards. macOS presents it through
AppKit and PDFKit. Linux hands the rendered document to `org.freedesktop.portal.Print` as an open
descriptor, so the spooled copy can go while the portal still holds it. A desktop with no print
dialog behind either reports the capability off.

Notifications are split the same way. They arrive from a Space's profile rather than from one page,
so the origin is all there is to identify the sender by; the shell asks the core which tab in that
Space owns the origin and whether it is entitled to interrupt: any page of the Space on show, and
otherwise only a retained tab. What it hands the desktop always names origin and Space, and the
answer comes back by a key of Omaweb's own, because the page waiting on it belongs to a tab in a
Space and none of that is the desktop's to keep. A desktop with no notification service reports so,
and the page is told its notification closed rather than being left waiting on an answer nobody can
give. A Private window raises none at all: a desktop notification records the origin in a list that
outlives the private session.

A page may start playing on its own, and what waits for the reader is the sound rather than the
playback: a silent video interrupts nobody, and refusing playback outright costs pages that work in
every other browser. Chromium's gesture requirement cannot separate the two, so the shell allows
playback and holds the sound instead. Every tab on an origin the reader has not dealt with is muted
at the engine, and the whole origin is heard the moment they deal with it, by touching the page or
by asking the row. That silence is never the reader's own muting: it is not written to the session,
and the row offers the sound back in the same place it offers to mute.

The Qt adapter draws PDFs in Chromium's sandboxed viewer, which carries its own find, zoom, print
and download in a toolbar inside the page; Omaweb's own find bar does not reach into that plugin. An
adapter without a sandboxed viewer downloads the document instead, and the shell reports the missing
capability.

Site-requested fullscreen is a state the shell is in rather than something an engine does to the
window: the adapter accepts the request and reports it with the origin, and the shell takes the
window fullscreen, stands the outline aside, names the origin in a notice, and always exits on
`Escape`. The fullscreen the reader asks Omaweb for is tracked separately, so handing one back never
takes the other away. The window is also the desktop's to move, since a platform menu command or
shortcut takes it in and out of fullscreen without asking Omaweb, so the shell reads its own state
off the window's visibility, and a page left holding a screen the reader has already taken back is
told it no longer has one.

## Touchpad history navigation

`QtHistorySwipeDispatcher` installs one application event filter and walks the input item's
ancestors to find its page's `QtHistorySwipe` recognizer. Each recognizer keeps its own gesture
state and locks an axis after six logical pixels, then asks the page once before taking a horizontal
gesture. The helper `history-swipe.js` runs in the application world, outside the site's JavaScript
world, and checks the scroll chain under the pointer, including open shadow roots and RTL scroll
positions. A frame, canvas, input, fullscreen page or opaque custom element refuses the gesture
rather than guessing about scrolling it cannot inspect. CSS horizontal overscroll containment also
refuses it. A site that implements gestures entirely in script is not fully described by these DOM
checks.

While that asynchronous query is outstanding, the native recognizer queues the input. A refusal or a
150 ms timeout replays it to the original page. An acceptance clears the pending page glide and ends
the page's scroll before taking over. Direction and distance remain native, including the fingers
lifting and duplicate end events, so a mouse wheel or the synthetic glide cannot navigate. The
recognizer exposes progress to `HistorySwipeFeedback`, which the UI attaches to each page, including
auxiliary windows. Hiding or destroying a page invalidates outstanding queries.

## Touchpad gestures

Three swipes run an action the reader picks in Settings, which `GestureSettings` reads from the
`gestures` object in `settings.json` and follows as the file changes. Each recognizer reads the
fingers and reports only a direction: 1 towards the next, -1 towards the previous. `Main.qml` runs
the action through `runSwipe`, so Back and forward, Switch Space and Switch tab mean the same thing
whichever swipe asked for them.

- Over a page, the engine view's `QtHistorySwipe` commits as above and emits `pageSwiped`.
  `TabEngineHost` hands it every page's action and distance. The view gates on the page's history
  only for Back and forward, and disables the recognizer for Nothing, so the page keeps the scroll.
  A page lent to a Tab window reports to that window, and a Tab window or a pop-up window runs Back
  and forward itself and treats the other actions as Nothing. The Glance relays its own.
- Over the sidebar, `SpaceSwipe` keeps its Space slide for Switch Space and emits `swiped` for
  anything else, with the list left where it is.
- Three fingers reach a Wayland client as `QNativeGestureEvent`s: a begin, a `PanNativeGesture` per
  movement carrying the compositor's delta, and an end, each with a finger count. Qt Quick would
  deliver them to the item under the pointer, which over a page is the engine's, so `WindowSwipe`
  filters its window's events before delivery. Qt maps a cancelled swipe to the same end event, and
  Hyprland 0.56 forwards a swipe its own gesture also acts on, so Omaweb cannot tell the two apart;
  Settings tells the reader to choose Nothing while Hyprland's gesture is on.

Every recognizer commits at the reader's distance or on a flick faster than 1000 px/s over the last
100 ms, and locks an axis after six logical pixels.

## Touchpad glide

Qt's Wayland plugin ends a touchpad scroll with `ScrollEnd` and sends no `ScrollMomentum` after it,
and QtWebEngine reads a momentum phase only on macOS, so Chromium has nothing to fling with and a
page stops the moment the fingers lift. `QtPageGlide` makes the glide in the browser, not the
engine. It watches the application's wheel events to the item QtWebEngine takes input through. When
fingers lift fast enough it holds the lift's `ScrollEnd` back and sends that item decaying
`ScrollUpdate`s, then the `ScrollEnd`. Chromium sees one gesture that has not ended, so scroll
latching sends the glide to whatever the fingers were scrolling. QtWebEngine builds a wheel's scroll
from its angle delta alone, which is why the glide's updates carry only that.

The constants are GTK 4's. `GlideSpeed` measures over `SCROLL_CAPTURE_THRESHOLD_MS` (150 ms) from
`gtkeventcontrollerscroll.c`, back from the lift rather than from the last movement. `GlideCurve`
falls as `exp(-4 t)` with `DECELERATION_FRICTION` from `gtkscrolledwindow.c`, and ends with less
than a page pixel to travel rather than at GTK's 0.1 pixels a second.

GTK stops a glide when the touchpad reports fingers at rest, the hold gesture of
`zwp_pointer_gestures_v1` version 3. Qt binds version 1 of that protocol for swipes and pinches
only, so `TouchpadHold` binds version 3 itself through Qt's public `QWaylandApplication` interface
and stops the glide on a hold.

Qt 6.12 delivers a touchpad's zero-delta `ScrollBegin` and `ScrollEnd` twice: its
`QWindowSystemInterface::handleWheelEvent` repeats any event whose delta is not on one axis alone.
During a glide the second lift is that copy, so it neither stops the glide nor reaches the page.
What the touchpad really delivers can be logged with `QT_LOGGING_RULES=omaweb.glide.info=true`: each
wheel event, the speed and duration at the lift, each hold, and why a glide stopped.

A Qt Quick `Flickable` stops at the lift for the same reason, so the same filter glides the chrome's
lists and panes, every item whose class inherits `QQuickFlickable` (#864). A `Flickable` scrolls a
touchpad by its pixel deltas and drags its content by their sum since the `ScrollBegin`, so the
glide measures pixels, sends updates that carry pixels, with the angle twelve times them as Qt's
Wayland plugin gives fingers, and ends with under a pixel to go. With the `ScrollEnd` held back, the
`Flickable` takes the updates as the fingers' own drag. A `ListView` may be dragged past its ends,
where the glide would hold it until it ran out, so the glide does not start at a view's end and
stops at the step that reaches it. A `Flickable` drops an event stamped no later than the one before
it, movement and all, and a busy machine can run two steps in one millisecond, so a view's glide
stamps each event at least a millisecond after the last. The UI tests compile the filter in, since
it needs Qt Quick and not QtWebEngine.

## Page context menu

Omaweb draws the page's context menu. The engine adapter accepts the engine's own context-menu
request, so no engine menu is ever shown, and reports the target as plain values rather than as the
engine's request object: no engine menu model or media enumeration crosses the engine-view contract.
The shell builds the rows from those values and runs them through the same commands the keyboard
uses.

## Keyboard navigation

Core loads and validates the versioned keybinding and site-passthrough policy. Engine adapters
receive the resolved configuration for the active URL and the shared page-command script through the
engine-view contract. The Qt adapter injects that script at document readiness; the UI-lab mock
accepts the same inputs, and the Ladybird adapter must inject the same script when ticket #7 adds
it.

Page commands ignore editable controls, IME composition, and unbound keys. Link hints use DOM
accessibility labels, CSS lengths that follow page zoom, and system-color keywords that remain
visible in forced-color modes. Which elements take a hint follows Vimium's rules, shadow roots
included, as `THIRD_PARTY_NOTICES.md` records: an element is hinted for its tag, a clickable role or
a handler, and only where it is on top. An element with only a `tabindex` is not hinted. Omaweb also
leaves out any control that matches `:disabled`.

## Window composition

Main and Private windows are frameless and expose explicit system-move and resize regions. Omaweb
does not draw visible window controls. Platform-native menus and keyboard commands retain minimize,
close, and quit behavior.

Qt Quick owns the browser chrome. Webpage viewports stay opaque. Omaweb-owned surfaces are alpha
over the desktop, with an opaque fallback for accessibility. Blurring what shows through is the
window system's: a small AppKit adapter installs it on macOS, while a Wayland compositor applies its
own and takes nothing from the client, so `installWindowChrome` is empty on Linux.

The macOS adapter applies that chrome when a window's surface is created and again after every
fullscreen transition. AppKit rebuilds a window's frame view across one, which takes back the
standard window buttons, drops the backdrop that was a subview of the old frame view, and returns
the window to an opaque background; nothing in the adapter reads the state it sets, so re-applying
it is the same as applying it. A window filling the screen squares its corners, and the backdrop's
mask follows. Auxiliary windows are deliberately framed dialogs and take none of this.

## Fast path

The default build uses C++23, Qt 6.11, CMake 3.30 or newer, Ninja, and Clang. Qt, Chromium,
Ladybird, and the Rust blocker never compile during ordinary application edits.

On the initial M2 Max development machine, provisional budgets are:

- QML-only change visible in under 2 seconds
- Ordinary incremental C++ rebuild and launch under 10 seconds
- Clean Omaweb build under 60 seconds, excluding prebuilt dependencies
- UI lab interactive within 500 milliseconds
- Browser chrome visible within 1 second warm and 2 seconds cold

These are budgets rather than measurements. `scripts/benchmark_build.sh` measures configure, clean
build, incremental rebuild, and no-op build against them. The runtime numbers are measurements the
tests keep: startup, session restore, tab switch, chromeless frame time and a frozen tab's memory
each have a probe that CI runs and fails when the number crosses its threshold. The sidebar, a Space
switch, the Omnibar and a Glance each have a probe of the interval between frames while they move,
measured against [ADR 0007](adr/0007-keep-dependencies-out-of-the-fast-build.md)'s budget of one
frame. The recorded baseline, the thresholds and the machine they came from are in
[the development guide](development.md#performance).

Those probes measure the browser's parts, on the offscreen platform and mostly without an engine.
What the assembled browser costs on a Wayland session is held separately, to
`performance/budget.json` by `scripts/benchmark_runtime.py`: process start to the window mapping,
the proportional set size of the whole process tree at rest, what each Space adds to it, whether a
frozen Space's pages are still running, what Content blocking adds to a page load whose hosts
resolve through a real DNS server, how soon such a page first paints, and what 20 and 50 live tabs
hold and the CPU they use at rest. CI runs it against the build it has already made and fails when a
ceiling is crossed. `scripts/benchmark_chromium.py` runs Speedometer, JetStream and MotionMark in
Omaweb and in two Chromiums, the latest stable one and the one the engine is based on, and only
reports. Both append their recorded runs to `performance/history.jsonl`.

Scrolling is in neither. CI has no GPU and no compositor of the kind a reader runs, so the first
paint the runtime budget holds is a software rasteriser's, which catches the browser drawing later
than it did but is not what a reader sees. Scrolling and a reader's paint timings stay on real
hardware, in the family of `scripts/check_theme_repaint.py` and `scripts/check_wayland_session.py`.
