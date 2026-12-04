# Omaweb

Omaweb is a keyboard-driven web browser. Omaweb is meant to be a daily driver on Linux, with
first-class Wayland support, and is distributed for no other platform. Its macOS build must stay
usable during development.

## Language

**Development engine**: The mature web engine used to build and validate Omaweb while the target
engine is not ready. QtWebEngine is the current development engine. _Avoid_: Fallback engine

**Target engine**: The web engine Omaweb ultimately intends to use for everyday browsing. Ladybird
is the current target engine. _Avoid_: Experimental backend

**Ladybird variant**: The separate, experimental build of Omaweb, `omaweb-ladybird`, that runs on
Ladybird at a pinned revision. It keeps its own data root and settings, never shares an Engine
profile with the Qt build, and reports each capability its adapter has not yet passed as off.
_Avoid_: Ladybird mode, Ladybird backend

**Local-development site**: A site operated by the reader for software development, reached through
localhost, an IP literal, or a reserved local-development domain. Omaweb may give it narrowly scoped
behavior that public sites never receive, such as a one-time overridable certificate exception.
_Avoid_: Trusted site, Project site

**Space**: A named browsing identity with its own logins, site data, permissions, history, session,
and tabs. Switching Spaces does not expose one Space's browsing identity to another. _Avoid_:
Workspace, container, profile (a Space is a browsing identity, not an Engine profile)

**Space colour**: One of six colours Omaweb owns that a Space is drawn in: orange, yellow, green,
teal, blue or violet. Each is a fixed OKLCH hue and chroma whose lightness the theme moves, so the
Space follows a theme change, and the reader may turn Space colour off for muted Spaces. _Avoid_:
Space hex, accent, palette name

**Project directory**: The folder on this machine a Space is for, with the address its app is served
at. `omaweb dev` sets it from the folder it runs in, and finds the Space again from that folder or
any folder below it. It may carry the agent command `:ask` runs in that Space instead of the global
one, with `{dir}` standing for the folder, and `:ask` starts the agent there. It stays on this
machine and outside the Sync projection, and a Private window never has one. _Avoid_: workspace
(Hyprland's), repo, Project Space

**Engine profile**: The directory where one web engine keeps its own state for one Space: cookies,
site storage, cache, and whatever else that engine writes for itself. A Space has one per engine
that has run in it, and a Private window's engine profile is temporary and shared. _Avoid_: Profile
directory, engine data, user data dir

**Pinned tab**: A tab saved within one Space and restored whenever that Space resumes. Its saved
address changes only when the user explicitly updates the pin. _Avoid_: Bookmark, favorite

**Keep active**: A Pinned-tab setting that lets its page continue running while the reader is
looking at something else, whether that is another tab of its own Space or another Space entirely.
Freezing does not reach it, so it is the one page the reader can rely on to still be doing something
when they are not there. The setting survives restart, and Omaweb always identifies the retained tab
and its resource use. _Avoid_: Background Space, never suspend

**Frozen tab**: A tab whose page has stopped running because the reader is not looking at it. It
keeps its document and everything the page holds, and continues where it stopped when the tab is
selected, rather than loading again. A tab an inspector is attached to, a tab making sound and an
Agent tab are not frozen, and neither is a Pinned tab marked Keep active. _Avoid_: Suspended tab,
sleeping tab, discarded tab

**Put-away tab**: An ordinary tab Omaweb closed because the reader had not shown it for longer than
the setting allows, kept in its Space's put-away list for 30 days and opened again from the History
sheet or the Omnibar. A tab in use some other way is never put away: a Pinned tab, a tab making
sound, an Agent tab, a split's tab, the tab Developer tools are attached to, a row being dragged,
and each Space's active tab. A tab in a Folder is never put away either: its page is released. The
list is not the recently closed stack, which holds only the reader's own closes. _Avoid_: Discarded
tab, archived tab, auto-closed tab

**Released page**: The page of a tab dropped while the tab stays: a Folder's tab once it has gone
unused past the age "Put away unused tabs" sets, the tabs of a Folder's Unload tabs, and every tab
of a Space's Unload Space, Pinned and active tabs included. The tab keeps its row, which looks like
any other, and its page loads again when it next comes on show, as a restored tab's does, so scroll
position and form state are lost. Hidden pages are frozen already, so only dropping the engine frees
anything. Which pages are released stays on this machine. _Avoid_: Unloaded tab, sleeping tab

**Sounding tab**: The tab that is making sound, and the one Omaweb announces to the desktop so the
media keys, the bar's media widget, and anything else that asks reach it. There is one for the whole
browser rather than one per tab: where two tabs are playing, the one that started last is the
Sounding tab, and when it stops or is paused the one still playing takes over. What the desktop is
told is what the page declares about itself, falling back to the tab's own title, and a tab that is
paused stays the Sounding tab so the next key press has somewhere to go. A Private window's Sounding
tab announces that something is playing and nothing about what. _Avoid_: Now playing, media tab,
active player

**Space at rest**: A Space with nothing open in it, because nothing has been opened yet or the last
page has been closed. Its only ordinary tab outside a Folder is blank. A Space at rest lists no such
tab and shows the Start page in place of a webpage; its Pinned tabs are unaffected. _Avoid_: Empty
tab, blank tab, new tab

**Folder**: A named row in the sidebar that holds a Space's ordinary tabs and splits, and collapses.
Folders stand in a block between the Pinned tabs and the ordinary tabs, one level deep, and a Folder
lasts until the reader removes it, with tabs in it or not. A new tab joins none. A Folder is a Sync
record of its own, and whether it is collapsed stays on this machine. _Avoid_: Tab group, section

**Split**: Two ordinary tabs of one Space shown side by side where one webpage would be, and listed
as one sidebar row. One of the two is the active tab; the other is the tab beside. A split belongs
to its Space, stays listed while the reader looks at other tabs, and ends when either tab closes or
leaves the Space. _Avoid_: Split view (as the name of the thing), tab group, pane group

**Tab beside**: The tab of a split that is on show but not active. Its page runs and is seen, and
nothing else about the browser answers for it until the reader focuses it. _Avoid_: Companion tab,
secondary tab, other pane

**Tab jump list**: The order in which a Space's tabs became active, kept in memory for the current
run and never written down. Every activation of a tab appends it, a tab listed earlier moves to the
end rather than appearing twice, and a tab that leaves the Space, closed or otherwise, leaves the
list. Jumping back and forward walks the list without changing it. A new activation after a jump
keeps the entries ahead of it: the tab it was made from moves to the end, and the new tab follows,
so a jump back returns to it. Each half of a split is its own entry. Each Space has one, and it
survives a switch to another Space and back. _Avoid_: Tab history, recent tabs, tab stack, last tab

**Start page**: What Omaweb shows where a webpage would be when there is none to show: a Space at
rest, `about:blank`, and, with "New tab shows the Start page" on, a new-tab request that has no
destination yet. It is the Omnibar at rest above the road's horizon, centred in the page area,
focused, over the CRT road, a Scene that fills the page area, drawn as the website draws it in a
viewport of that size, and never runs under the sidebar. It costs no engine. With the switch off, a
new-tab request over a page opens the Omnibar over that page instead. With it on, the Start page
stands over the page on show until `Escape` gives that page back. _Avoid_: Home page, new tab page,
about:blank, speed dial

**Scene**: The drawing behind the Start page, and nothing else: the host sizes it, keeps its clock
and shows it, through the CRT glass when it declares one. A Scene may also name the light it casts,
which the host lays on the page, as the website's Omnibar catches the sun at its rim. Omaweb ships
six, and the reader chooses one in Settings, or None for the sidebar's fill. The night road, the CRT
road, is a night drive in the theme's colours that the website draws from the same parameter file,
`share/scenes/crt-road.json`. The night sky, `share/scenes/night-sky.json`, is a star field with
comets falling behind a dark planet's limb, after Netscape Navigator's throbber. The Game of Life,
`share/scenes/game-of-life.json`, is Conway's cellular automaton, a cell to each of the Scene's
pixels, kept alive by random soups and glider guns. The vector terrain,
`share/scenes/vector-terrain.json`, is wireframe mountains over a perspective grid with a crescent
moon, after Battlezone, in glowing lines. The radar, `share/scenes/radar.json`, is a phosphor sweep
turning across the page area from behind the Omnibar, over range rings and spokes, with a blip for
each open tab in the Space, and its beam faintly catches the Omnibar's rim where it leaves it.
Hyperspace, `share/scenes/hyperspace.json`, is the view out of a cockpit window, a star field over a
faint nebula whose stars stretch into streaks from behind the Omnibar on a commit. Only the browser
draws the sky, the Game of Life, the vector terrain, the radar and hyperspace. _Avoid_: Wallpaper,
background

**Shortcut sheet**: The browser's keyboard commands and the keys that run them, read from the live
keymap. `?` or `Primary+/` summons it over a page or over the Start page, and `Escape` closes it.
_Avoid_: Cheat sheet, keymap sheet, Start page

**Private window**: A temporary browser window whose browsing identity is separate from every Space
and whose distinct appearance identifies it as private. Private windows share temporary state with
each other only while at least one private window remains open. _Avoid_: Private Space, incognito
Space

**Link rule**: A pattern and where a link from another app that matches it opens: one of the
reader's own Spaces, by name, or a Private window. It applies only to an address handed over from
outside the browser, never to a link clicked in a page or an Agent's `open`. Site information edits
the first rule that takes the page on show, whatever its pattern, or adds a whole-site rule, the
page's registrable domain after `*.`, when none does. _Avoid_: Routing rule, Space rule, redirect

**Private accent**: The one colour a theme names for its Private windows. Omaweb derives the grounds
it is cast over, the Private window, sidebar, surface and hover fill, by tinting each of the theme's
own surfaces towards it, so a theme identifies private browsing by naming a hue rather than by
naming a palette, and a Private window keeps the darkness the theme drew its chrome in. A theme that
names a ground itself keeps it. _Avoid_: Private colour, incognito accent

**Agent accent**: The one colour a theme names for an Agent's hands: the mark, stripe, last act and
Stop on an Agent tab's row, the mark on the Space holding it, and the bar over an Auxiliary window
an Agent drives. It is the Omarchy terminal's cyan, kept apart from the accent and legible on the
window and the sidebar. _Avoid_: Agent colour, bot colour

**Glance**: A page opened by a link that asked for a new tab, shown over the tab it came from
instead of as a tab. It runs on the Space's engine profile and records its visits, but it is not
listed, saved, or synced, and the chrome goes on answering for the tab beneath, except back, forward
and reload, which its controls and the commands take to its own page. It ends with `Escape`, the
close-tab command, or anything that changes the tab on show, and one command keeps it as an ordinary
tab, page and all. _Avoid_: Peek, preview, popup, quick look, overlay tab

**Auxiliary window**: A temporary, minimally framed window requested by a site to complete a flow
such as authentication or payment. It inherits the browsing identity of its opener and is not an
ordinary Omaweb browsing window. _Avoid_: Browser window, pop-up tab

**Tab window**: A window of its own that shows one tab of a Space instead of the main window, so a
page can sit on another monitor. The tab stays listed, saved and synced with its Space, keeps
running whichever Space the main window shows, and comes back in its Tab window after a restart.
Popping a tab out opens one; putting it back, or closing the window, returns the tab to the main
window. _Avoid_: Torn-off tab, detached tab, floating tab, second browser window

**Keyboard navigation**: An optional first-party command layer for controlling Omaweb and the active
page without a pointer. It provides the same user-facing commands with every engine and lets sites
receive selected conflicting keys. _Avoid_: Vim mode, Vimium extension

**Omnibar**: One field and one ranked list for opening addresses, searching, switching to an open
tab or a Space, and invoking browser commands. Over a page it is a centered overlay; on the Start
page it is at rest above the road's horizon. The tab on show is never listed. A new-tab request
creates its tab only after the user commits a destination in the Omnibar. _Avoid_: Command bar,
omnibox, command palette, command panel

**Command scope**: The Omnibar narrowed to browser commands, shown as a leading `:` in the field.
Typing `:` into the field enters it and backspacing the `:` leaves it, keeping the typed text.
_Avoid_: Command mode, command panel

**Sidebar cursor**: The sidebar row that holds the keyboard, drawn in the accent while the sidebar
has focus. `j` and `k` move it through the pins, the Folders and then the ordinary tabs without
changing the page, `l` opens its tab, or opens or collapses its Folder, and hands the keyboard to
the page, and `h` returns it to the tab on show. It is never the mark of the tab on show, and no row
carries it while the page has the keyboard. The same mark shows which of a Glance's controls holds
the keyboard. _Avoid_: Selection, highlight, focused tab

**Mark**: The accent wash that puts an ordinary sidebar row among the rows an action acts on
together. A marked row draws a softer wash than the row on show, with no bar, and does not hold the
keyboard: the Sidebar cursor does, so a row can have one, the other or both. Marks are kept for the
Space on show only, never saved or synced. _Avoid_: Selection, selected tab, multi-select

**Key label**: The key a control answers to, laid over the control while Primary is held on its own.
A chord on Primary alone is labelled by the key that finishes it, a chord with more keys in it
whole, and a single key by itself, only while single keys are answered. The labels read the live
keymap and go the moment Primary is released or another key joins it. _Avoid_: Shortcut badge, key
hint

**Space notice**: The name of the Space a switch arrived in, shown at the top of the page for about
a second. With the window title, it names the Space the footer shows only by its colour. A Private
window has none. _Avoid_: Space toast, Space banner

**Developer tools**: The inspector supplied by the current web engine and attached to one tab.
Omaweb opens it, positions it, and draws it in the browser's own theme, but does not normalize its
interface or debugging protocol across engines. _Avoid_: Diagnostics, DevTools platform

**Problem report**: The text Omaweb writes for the reader to file an issue with: versions, what
sites see, settings that differ from their defaults, Sync's state, extensions, the last crash, and
the tab it was started from, with addresses redacted. Omaweb never sends it. _Avoid_: Bug report,
diagnostics, support info

**Problem recording**: What happened in a window's tabs while the reader reproduced a problem,
started and stopped by the reader, kept in memory only, and taken into the next Problem report.
_Avoid_: Log, trace, session recording

**Diagnostic override**: A named change to what Omaweb presents to sites, such as the version it
reports, made for one run to test a suspicion and listed in any Problem report from that run.
_Avoid_: Debug flag, spoof, diag build

**Agent**: A program the reader runs, such as a coding agent or their own script, that drives Omaweb
through its control socket. Browser commands are open to every Agent; reading or driving a page
needs Allow agents and, outside an Agent Space, a Space grant. Omaweb holds no model and no provider
credentials; the Agent is always the reader's own. A connection names itself for the activity log
and the markers, but the name is not an identity. _Avoid_: Bot, assistant, automation, Diagnostics
client

**Agent skill**: The skill the `omaweb-cli` package installs under
`/usr/share/omaweb/skills/omaweb`, which teaches a coding agent the `omaweb` CLI. Turning on Allow
agents links it into each installed coding agent's skills directory. A coding agent is the program,
such as Claude Code or Codex; it is an Agent once it connects to the socket. _Avoid_: plugin, MCP
server (`omaweb mcp` is a second way in, not the skill)

**Agent Space**: A Space an Agent created, which Agents may use without a Space grant. It is marked
as an Agent's, and the reader can take it over, which removes the mark and keeps the Space. A
temporary Agent Space is deleted with its Engine profile when the connection that created it closes.
_Avoid_: Bot Space, sandbox, throwaway profile

**Space grant**: The reader's standing permission for Agents to use a Space they did not create,
given once from a prompt and kept until revoked in Settings. It belongs to the Space rather than to
any Agent, stays on this machine and is outside the Sync projection. A Private window can never be
granted. _Avoid_: Agent permission, Site permission, pairing

**Agent tab**: A tab an Agent is attached to. Its row in the sidebar carries the mark, a stripe and
the Agent's last act, and Stop on hover, and the Space holding it is marked too; its page is left as
the site drew it. Stop closes the Agent's whole connection, as if the Agent had quit, and revokes
nothing. It is not frozen and stays rendered behind the page on show, so an Agent can work in a
Space the reader is not looking at, and an Agent tab never takes the reader's focus. Its JS dialogs
go to the Agent, its downloads to a directory of the connection's own, its file chooser takes only
files the Agent names in an Agent Space, and an Auxiliary window it opens is the Agent's too.
_Avoid_: Automated tab, bot tab, controlled tab

**Main world**: A page's own JavaScript world, where its globals, functions and framework state are.
Besides Omaweb's vendored scriptlets, only an Agent reaches it, with `eval --main-world` in an Agent
Space through the engine's per-page inspection session. A Web extension never does. _Avoid_: Page
context, top world, unsafe eval

**Isolated world**: The JavaScript world plain `eval` runs in. It shares the page's document but not
the Main world's globals, and the page cannot see into it. _Avoid_: Application world, sandbox,
content-script world

**Web extension**: A third-party browser package that can modify pages or add browser behavior
through a supported WebExtensions contract. _Avoid_: Feature module, plugin

**Known extension**: A Web extension Omaweb names on its own, with its source and license, so a
reader enables it in Settings with one action rather than by installing a package. Omaweb loads no
Web extension it has not named, and a Known extension runs only on an engine that reports it can
host one. _Avoid_: Installed extension, vendor extension, password-manager extension

**Feature module**: An optional Omaweb component that adds a first-party product capability without
becoming part of the browser core. Account and Sync are Feature modules. _Avoid_: Extension, plugin

**Account**: An optional identity used by a Feature module to access remote services. An Account is
never required for local browser features. _Avoid_: Space, browser profile (an Account is remote
identity, not an Engine profile)

**Sync**: An optional Feature module that copies selected non-secret browser state between Omaweb
installations through a replaceable provider. _Avoid_: Backup, account

**Sync projection**: The positive allowlist of browser state Sync may copy: Space names, colours and
order, ordinary and Pinned open tabs, Folders with their members, approved Settings, keybindings,
Site styles, and filter subscriptions. Active Space and tab selection stay local, as do which
Folders are collapsed and which pages are released, and Browsing data and every Private window are
outside the projection. _Avoid_: Browser backup, profile snapshot, all settings

**Site permission**: A Space-specific decision that allows or blocks an origin from using a
protected browser capability. A Private window retains its Site permissions only while the shared
private session exists. _Avoid_: System permission, engine permission

**Browsing data**: What a Space accumulates as it is used and can be cleared without unmaking the
Space: its cookies, site storage, cache, Site permissions, history with the favicons its pages
showed, and Form history. Browsing data is cleared by category and time range, and clearing it
leaves the Space itself, its Pinned tabs, its name and colour, and everything the reader configured
about the browser. Deleting a Space is the separate act that removes the Space as well. _Avoid_:
History, cache, site data, user data

**History search**: The Omnibar's search of the addresses and titles a Space has visited, answered
off the interface's thread while the reader types. It reads one Space, the one on show, and answers
only the most recent request. A Private window keeps no history, so it has none to search and is
answered with nothing. _Avoid_: Autocomplete, suggestions, omnibox search

**Form history**: What a Space keeps of the values the reader typed into ordinary text fields of
forms they submitted, by the field's name, and offers again in a suggestion list Omaweb draws under
the next field of that name to have focus. A value reaches the page only when the reader accepts it.
Password fields, fields the page marks not to be remembered, and card numbers are never kept, a
Private window keeps and offers none, and it is outside the Sync projection. _Avoid_: Autocomplete,
autofill, saved form data

**Address**: A name, street, postal code, city, country, phone and email the reader saved in
Settings to fill forms with. Addresses are the reader's rather than a Space's, offered in every
Space in the suggestion list under a field the page marks as part of an address, and accepting one
fills the address fields of that form. A Private window offers none, and they are outside the Sync
projection. _Avoid_: Autofill profile, contact

**Payment card**: A card number, the name on the card, its expiry and a nickname the reader saved,
kept in the desktop's Secret Service and nowhere else (ADR 0053). Cards are the reader's rather than
a Space's, offered in every Space in the suggestion list under a field the page marks as a card's,
on a secure page only, and picking one fills that form in that field's frame. The security code is
never kept. A Private window neither offers nor saves one, and they never enter Sync. _Avoid_:
Credit card, saved card data

**Keyring**: The desktop's Secret Service as the reader meets it: `gnome-keyring` on Omarchy,
KWallet on KDE. Payment cards and Sync's tokens are kept there. Where a desktop has none, Settings
says it offers no secret store. _Avoid_: Wallet, password store

**Engine suggestion**: A search term a search engine proposes for the text typed into the Omnibar so
far. Omaweb asks for them only after the reader turns them on, never in a Private window, and only
from an engine that names where to ask. Choosing one searches for it with the engine that proposed
it. _Avoid_: Remote suggestion, search suggestion, autocomplete

**Site information**: What Omaweb states about the site on show, for the Space it is on show in: its
origin, the connection the engine reports and the certificate it arrived over, the requests Content
blocking refused, the cookies and site data the Space holds, the third parties the page was refused
or allowed, the origin's Site permissions, where a link to the site from another app opens, and the
confirmed ways to clear its data or reset those decisions. A card floating from the address
trigger's button, which reports the connection from the engine's own facts and never from the
address itself; also opened by its command. It never states what the engine cannot do, which is
Settings' to say. _Avoid_: Site status, page info, security panel

**Certificate exception**: A reader's decision to let one blocked certificate failure through.
Omaweb offers it only for an engine-overridable, non-fatal failure in a Local-development site's own
main frame, and writes nothing down, so a later session asks again. The engine holds the exception
for the rest of the session and cannot be made to forget it, so Site information and the address
trigger keep reporting the connection as in error for as long as it stands. _Avoid_: Trusted
certificate, security exception, certificate override

**Global Privacy Control**: The one signal Omaweb sends every site about the reader: `Sec-GPC: 1` on
every request an Engine profile makes and `navigator.globalPrivacyControl` reading `true` in every
frame, which a site bound by the CCPA and the state laws written after it must treat as an opt-out
of sale and sharing. It is one setting for the whole browser, on by default, kept with the reader's
configuration, and every Space and Private window sends it alike. _Avoid_: Do Not Track, DNT,
privacy header, opt-out signal

**WebRTC address policy**: What a page's call may learn about the reader's network. WebRTC gathers a
candidate address on every interface the host has and hands the list to the page before any call is
placed, so the policy offers the public interface only: the address of the default route, which is
what a call connects through, and not the reader's LAN address or the one a VPN hides. It is one
setting for the whole browser, on by default, kept with the reader's configuration beside Global
Privacy Control, and every Engine profile, a Space's and the Private windows' shared one, carries it
alike. Off is for a reader whose peer is on their own network. _Avoid_: WebRTC leak protection, IP
leak, disable WebRTC

**Third-party cookie allowance**: A temporary permission for one origin to keep cookies and site
storage while embedded in another site, granted for a named authentication or payment flow inside
one Space. It is held in memory only, listed in Site information, and revocable there, so it cannot
cross a Space or outlive the session that granted it. _Avoid_: Cookie exception, tracking allowance

**High-risk download**: A file intended to be run, installed, or mounted: an executable, script,
installer, disk image, or archive. Omaweb identifies the type before downloading it, never opens it,
and removes its execute permissions. _Avoid_: Dangerous file, malware, unsafe download

**Download disposition**: What Omaweb decides about a download request before it starts: accept it,
ask the reader to confirm it, ask whether the origin may download by itself, refuse it, or ask where
to put it. _Avoid_: Download rule, download action

**Held download**: A download that Omaweb cancels while waiting for the reader. The engine requires
a synchronous decision, so it cannot pause the request. If the reader accepts, the page requests the
file again. _Avoid_: Paused download, pending download, blocked download

**Download record**: What a Space remembers about a download once it is no longer running. A Private
window keeps none, so a download there is only ever running. _Avoid_: Download history entry, saved
download

**Download activity**: What a window's running downloads add up to: how many there are and how far
along they are together. What the Download mark reports. _Avoid_: Download progress, download status

**Download mark**: The Status island's mark for active downloads. It shows their count and combined
progress, and opens the island on their progress by file, which leads on to the downloads section.
It uses the window's live downloads, so it also works in Private windows. After the last download
finishes, the mark remains until the saved-file notice closes. _Avoid_: Download badge, progress
bar, download indicator, download tray

**Status island**: The capsule centred above the sidebar footer that holds the marks of what is
happening now: a running Problem recording, the Download mark and the Release mark, each only while
it applies. It is absent while none does. One mark wears a short label, several are icons, and a
mark with more to say opens the island in place, upward, into its detail. _Avoid_: Status bar,
status pill, tray, notification area

**Release check**: The once-a-day question Omaweb asks GitHub about its own age. It sends nothing
about the machine, runs off the engine so it belongs to no Space, and is silent when it fails. A
Setting turns it off. _Avoid_: Update check, auto-update, version ping

**Release mark**: The Status island's mark for a release newer than the running build. It names the
version and what to run to get it, leads to the release notes, and is not shown in a Private window.
Omaweb never installs the release itself. _Avoid_: Update badge, update banner, upgrade prompt

**Upgrade notes**: The release notes of the running release, opened once on the first launch after
an upgrade, as a tab behind the page on show. They open in the Space on show, or in the reader's own
Space shown most recently when an Agent Space is on show, and wait for a later launch when every
Space is an Agent's. The newest release launched is kept on this machine and is outside the Sync
projection. A first install, the same release, a downgrade and a return to a release already
launched open nothing, and a Private window never opens them. _Avoid_: What's new, changelog popup

**Engine security baseline**: The approved QtWebEngine version and the latest Chromium security
patch it includes. Settings reports whether the running build meets the baseline, and CI checks for
upstream changes each week. Builds below the baseline are unsupported previews. _Avoid_: Minimum Qt
version, supported engine

**Hardware video decode**: Video frames decoded by the GPU rather than by the CPU, which Omaweb asks
the engine for and a VA-API driver on the host answers. A host with no working driver decodes in
software and starts normally, so the driver is a host's choice rather than a requirement of the
browser. _Avoid_: GPU acceleration, VA-API, hardware acceleration

**Content blocking**: Omaweb's built-in removal of unwanted network requests and page elements using
subscribed filter lists. Content blocking is a browser capability and does not depend on an
installed extension. _Avoid_: Ad-blocking extension

**Known list**: A filter list Omaweb names on its own, with its source and license, so a reader
subscribes it in Settings with one action rather than by address. EasyList and EasyPrivacy are Known
lists subscribed on a first run; EasyList Cookie is a Known list subscribed only when the reader
asks. Subscribed, a Known list is a subscription like any other. _Avoid_: Built-in list, preset,
recommended list

**Refusal tally**: What Content blocking refused for one page address in one Space: how many
requests the document loaded there has been prevented from making. A new document at that address
starts the tally again, and a navigation within that document carries it on, so the tally follows
the document rather than the reader's sense of a new page. Two tabs on the same address in the same
Space read the same tally. _Avoid_: Blocked count, blocked-request total, blocked requests

**CNAME uncloaking**: Content blocking checking a subresource request the lists let through again
under each name in its host's DNS CNAME chain, so a tracker served from a site's own subdomain is
refused as the tracker it is. The engine resolves the host for Content blocking; a canonical name on
the request's own site is not checked. An uncloaked refusal counts in the Refusal tally and is
listed in Site information under the address the page asked for. _Avoid_: CNAME blocking, DNS
filtering

**Secure DNS**: The reader's choice to have every name the browser looks up resolved over
DNS-over-HTTPS by a resolver they chose, instead of by the system's resolver. Off by default,
browser-wide, and secure only: a resolver that cannot be reached fails the lookup rather than
sending it in the clear. _Avoid_: DoH, encrypted DNS setting, private DNS

**URL reputation**: An optional browser capability that checks an address or download against a
provider's current phishing, malware, or software-reputation data. Content blocking may refuse some
known malicious addresses but is not URL reputation. URL reputation is not part of Omaweb's
daily-driver contract. _Avoid_: Safe Browsing, malicious-site blocking

**Substitute resource**: A small stand-in body from the vendored uBlock Origin library that Omaweb
serves in place of a request a filter list's rule names with `$redirect`. A filter list names a
Substitute resource and never supplies its body. _Avoid_: Redirect resource, stub, mock response

**Scriptlet**: A function from the vendored uBlock Origin library that a filter list's rule names
and supplies arguments for, run in a page before the page's own scripts. A filter list names a
Scriptlet and never supplies its code. _Avoid_: Injected script, user script

**Site fullscreen**: A page holding the whole screen because the site asked for it. It begins with a
notice naming the origin and always ends with `Escape`. It is separate from the fullscreen the
reader asks Omaweb for, and handing one back never takes the other away. _Avoid_: Fullscreen mode,
video fullscreen

**Browser theme**: The installed Omarchy theme the whole browser draws its Theme palette from, and
so its chrome, the colour scheme pages are told and its accents. It is the desktop theme, the one
Omarchy is set to, unless the reader picks another for the browser alone. The app icon belongs to
the desktop and keeps the desktop theme. _Avoid_: Omaweb theme, appearance, light or dark mode

**Theme palette**: A complete, versioned set of visual values that defines Omaweb's current
appearance, including the semantic opacity values for its interface surfaces and the type family and
base size they draw with. Omaweb can replace the active theme palette while running. _Avoid_: Theme
injection, color scheme

**Desktop text scaling**: The factor the desktop asks every app to enlarge its type by. Omarchy sets
it from its text size. _Avoid_: DPI, display scale, font scaling

**Page scale**: The size every page is drawn at before a tab's own zoom. It is the Desktop text
scaling until the reader sets it. _Avoid_: Default zoom, global zoom, page zoom

**Page darkening**: The engine drawing a page that has no dark theme of its own dark, when the
reader has turned it on in Settings. It is off by default, does not follow the Browser theme, and
leaves a page whose own ground is already dark as written. It can be turned off for one site in a
Space from Site information: a registrable domain, or the host and port of `localhost` or an IP
address. _Avoid_: Dark mode, force dark, dark reader

**Site style**: The reader's own CSS for a site, a `<host>.css` file in `styles/` in the
configuration directory that styles the host and every host under it. It applies whether or not
Content blocking is on for the site, everywhere but an Agent Space, and an edit restyles open pages
at once. _Avoid_: User style, user stylesheet, custom CSS

**Site style panel**: The panel docked opposite the sidebar, beside the page, where the reader
writes the Site style of the page's site and hides parts of it. "Style this site" in the page menu
or the Omnibar, or `Primary+Shift+S`, opens and closes it. It follows the page on show and is not
offered in an Agent Space. _Avoid_: Boost, style editor, sidebar

**Picker**: The Site style panel's way of hiding an element by pointing at it: hover highlights, a
click picks, the keys move the pick, and Hide writes a rule for it into the site's file, on a line
marked `/* Hidden by Omaweb */`. _Avoid_: Zapper, element zapper, inspector

**Zoom**: A tab's own enlargement of its page over the Page scale. It belongs to the tab and never
to a site. _Avoid_: Site zoom, page scale

**Transparent surface**: An Omaweb-owned interface region whose theme allows the desktop to remain
visible behind it. Webpage viewports are not Transparent surfaces. _Avoid_: Transparent webpage,
click-through region
