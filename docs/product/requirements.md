# Omaweb product requirements

## Product

Omaweb is a keyboard-driven browser. Linux with first-class Wayland support is its distribution
platform. The Qt build may run on macOS for development and testing, but Omaweb does not distribute
macOS builds. The main application window is frameless, uses vertical tabs, and has transparent
browser-owned surfaces.

QtWebEngine is the Development engine. Ladybird is the Target engine. They ship as separate
application build variants and share Omaweb's browser model, interface, settings, and
engine-contract tests. The Qt build may satisfy a capability before Ladybird; the Ladybird build
reports the gap and remains experimental rather than imitating behavior it cannot provide.

The Ladybird variant, `omaweb-ladybird`, keeps its own data root and settings, apart from the Qt
browser's, so the two never write the same files and an alpha engine cannot reach the reader's real
profile. Each Space has its own Ladybird Engine profile. Until its adapter passes the engine
contract for a capability, the variant reports that capability off
([ADR 0073](../adr/0073-keep-the-ladybird-variant-apart-from-the-qt-browser.md)).

## Required browsing model

- One persistent ordinary main window with no title bar or visible window controls. Omaweb does not
  create additional ordinary browser windows. A tab can pop out into a Tab window of its own and
  stays a tab of its Space, listed in the main window's sidebar
  ([ADR 0062](../adr/0062-pop-a-tab-out-instead-of-opening-windows.md)).
- Any number of named Spaces. Each Space isolates logins, cookies, site data, permissions, history,
  sessions, ordinary tabs, and pinned tabs.
- Only the active Space keeps live pages by default. A Pinned tab with Keep active enabled continues
  running while its Space is inactive, as do a tab in a Tab window and a tab while Developer tools
  remain attached. Omaweb identifies every retained tab and its resource cost.
- A Space's other tabs keep their pages frozen while it is away. Unload Space releases every page of
  one Space at once, Pinned tabs, Folder tabs and its active tab included. Each tab keeps its row,
  its place, its Pinned state and its Folder, and its page loads again when it next comes on show,
  as a restored tab does, so scroll position and page state are lost. It spares the tab on show and
  the one beside it, Keep active, a tab in a Tab window, a tab making sound, the tab Developer tools
  are attached to, a row being dragged and an Agent's tab while the Agent is attached. The command
  list's Spaces group offers Unload Space for the Space on show and Unload with each other Space's
  name, so an away Space is released without switching to it. Each Space's row in Settings has an
  Unload button and shows what the Space's pages hold, such as "3 pages · 1.2 GB". A Private window
  offers neither.
- What a page holds is its renderer's memory in RAM and in swap: its proportional set size, which
  counts the engine's shared libraries for its share rather than once per renderer, plus `VmSwap`. A
  renderer drawing several of a Space's pages is counted once. A released page, and a page whose
  renderer has ended, hold nothing. Settings' Keep active list, its Space rows and Telemetry's
  memory per Space read the same figure.
- `pop-out-tab` moves an ordinary or Pinned tab's live page into a Tab window, with no reload; a
  split's tab leaves its split, a Glance is kept as a tab first, Agent activity has no page to lend
  and stays, and a Private window has none. A Tab window that cannot build its page within five
  seconds puts its tab back. The Tab window has no sidebar, opens with the Wayland app id
  `omaweb-tab` where Qt allows it and is first titled "Omaweb tab window". A slim strip shows the
  address, the site information and the Space; `toggle-tab-window-strip` hides it, and it comes back
  on a change of site and while a prompt needs it. The tab is listed in its Space's sidebar with a
  window mark, saved and synced as any tab, and is never the main window's active tab: popping out
  the tab on show shows the next one, and selecting its row raises the Tab window. Its page never
  freezes or is put away, and a page that asks for fullscreen fills the Tab window, never the main
  window. Its prompts show in the Tab window, answered in its own Space as its site's downloads are,
  and its downloads count in the main window's Download mark. A link that asks for a new tab opens a
  Glance there, or a new Tab window in the same Space with Glance off or when the Glance is kept; a
  background request opens a tab in that Space's sidebar. Closing the window or `put-back-tab`
  returns the tab to the sidebar, live; close-tab closes it. Being popped out, and the strip's
  state, are kept on this machine and never synced, and a restart brings the window back without its
  position or size.
- Private browsing uses separate frameless windows and one temporary identity shared until the last
  Private window closes.
- A link from another app, handed over through D-Bus `Open` or as the launch address, opens where
  the first Link rule that matches it names, and in the Space on show when none does. The rules are
  `"link-rules"` in `settings.json`, an ordered list of `{"pattern", "space"}`, applied live from
  the file and carried by Sync. A pattern is a host, optionally after `*.`, then optionally a path
  prefix ending in `*`: `*.acme.com` matches `acme.com` and every host under it, `github.com/acme/*`
  matches `/acme` and the paths under `/acme/`. A host outside ASCII is written in its `xn--` form,
  and only `http` and `https` links match. A target is one of the reader's own Spaces by name, or
  `"private"`, which opens the link in the Private window shown most recently or a new one. A routed
  link opens as a new tab in its Space, switches to that Space, raises the window and shows the
  Space notice. A rule naming a Space that does not exist, or an Agent Space, opens the link where
  it would have gone with a page notice, "No Space named Work, opened here", and Settings marks the
  rule. A link clicked in a page and an Agent's `open` are never rerouted. Settings lists the rules
  under Links from other apps, one row each with a pattern field, a Space picker that offers Private
  window, a drag handle to reorder and a remove button, and marks a pattern that does not parse; the
  rule is ignored until it is fixed. Renaming a Space rewrites the rules that name it, and deleting
  one names its rules in the confirmation and deletes them with it.
- Site information edits the Link rule that takes the page on show. Its row reads "acme.com opens
  in", a picker of the reader's Spaces, Private window and The Space on show, with a muted line
  under it, "from other apps", plus " · rule: <pattern>" when that rule is narrower than the whole
  site. The site is the page's registrable domain, as Qt's public suffix list names it, so
  `app.acme.com` and `www.bbc.co.uk` give `acme.com` and `bbc.co.uk`. The picker shows and edits the
  first rule that takes the page, whatever its pattern: choosing a Space or Private window changes
  that rule's target where it stands, and choosing The Space on show removes it, with any copy of
  its pattern, which leaves the next rule that takes the page, if any. With no rule taking the page,
  choosing a Space or Private window adds the whole-site rule, `*.acme.com`, after the reader's own.
  The row is absent in a Private window, in an Agent Space, on Omaweb's own pages, and for an
  address with no registrable domain, such as an IP address or `localhost`.
- Site-requested Auxiliary windows are allowed for authentication, payment, and similar flows. A
  page's other new-window requests open a Glance over the page on show, or a tab where the reader
  has turned the Glance off; a background-tab request, from a middle click or the background link
  hint, opens a tab behind either way.
- Pinned tabs belong to one Space and restore with it. Bookmarks are not part of Omaweb.
- Downloads are application-wide. Private downloads remain on disk but do not enter persistent
  download history.
- Zoom and mute belong to a tab, survive navigation and restart, and never become origin-wide
  preferences. New tabs start at 100 percent and unmuted.
- A split shows two ordinary tabs of the Space on show side by side, listed as one sidebar row of
  two halves, with a draggable divider that starts in the middle and is remembered only while the
  window lives. The focused pane's tab is the active tab: the address field, find bar, notices,
  prompt bars, loading indicator, zoom, Site information button and navigation follow it, and the
  tab beside shows its page and nothing else until it is focused. Both panes run; a split of an away
  Space freezes like its other pages. Focus moves by a press in the other pane, by `Primary+;`, or
  by the key that moves the keyboard to the region on that side. A split is entered from another
  row's Add split view, which pairs it with the active tab, or from the active row's, which puts a
  blank tab beside it and focuses it; the Omnibar's Add split view command offers a chooser of the
  unpaired ordinary tabs, headed by a blank tab. Selecting any other tab shows it alone and leaves
  the row in place; either half brings the split back, and tab cycling treats the row as one stop
  entered on its last-focused half. Separate split view puts two adjacent ordinary rows back.
  Closing either tab, or moving one to another Space, ends the split. Pinned tabs are never paired,
  a tab is in at most one split, and a split's tab is separated before it can be pinned or moved.
  The pairing is kept with the Space's tabs and restored after a restart, and is not part of the
  Sync projection.
- Each Space keeps a Tab jump list: the order its tabs became active, without repeats, at most 32
  entries. `Primary+O` jumps back to the tab before the one on show in that list and `Primary+I`
  jumps forward again. A jump changes no entry. A tab selected by any other route after jumping back
  is added at the end, after the tab it was selected from, so the entries ahead are kept and a jump
  back returns to that tab. Each half of a split is its own entry. A tab that closes leaves the
  list. The list survives a switch to another Space and back, starts afresh on the tab a restart
  restores, and is never written down or synced. A Space at rest jumps between its Pinned tabs as
  any Space does. At either end of the list the keys do nothing and show nothing.
- Each Space retains its 25 most recently closed tabs across restart. Reopening restores address,
  title, pin state, zoom, and mute in reverse closing order. A Private session keeps the same stack
  only in memory.
- An ordinary tab not on show for longer than the Settings row "Put away unused tabs" allows (Off, 1
  hour, 12 hours, 1 day or 1 week, 12 hours by default) closes into its Space's put-away list. Its
  age is the wall-clock time since it was last on show, counted across sleep, restarts and time in
  other Spaces, and kept with the Space's tabs; a tab stored before the time was kept counts from
  the first start that finds it. Pinned tabs, Keep active tabs, a tab in a Tab window, a tab making
  sound, an Agent tab while an Agent is attached, both tabs of a split, a tab with Developer tools
  attached, a row the reader is dragging and each Space's active tab are never put away. Omaweb
  checks at startup, on a Space switch, before the Space arriving is shown, and every five minutes,
  across every Space. The list keeps each tab's address, title, zoom and mute for 30 days, is listed
  newest first in the History sheet's `put away` group, by title, host and age, and is ranked with
  History in the Omnibar. Reopening one opens a new tab as reopening a closed tab does, and removes
  it from the list; the recently closed stack holds only the reader's own closes. Clearing a Space's
  history over a range clears what it put away in that range, and deleting the Space deletes the
  list. The list and the setting are outside the Sync projection. The first put-away of an
  installation shows a notice once, with a way to the setting. Private windows never put tabs away
  and have no list.
- Startup restores the last active Space, tabs, Pinned tabs, retained-tab settings, sidebar state,
  zoom, and mute. Private windows never restore.

## Interface

- The vertical sidebar shows the active Space. From top to bottom, it contains the navigation row,
  current-address trigger, pinned tabs, ordinary tabs, and footer. Pinned tabs use icon-only buttons
  in full-width rows with capacity for three to five tabs. Incomplete rows divide their width among
  their tabs. Ordinary tabs use single-line rows. The navigation row puts Settings first, then the
  sidebar button, followed by back, forward, and reload. The footer is the Spaces alone, centred
  while every Space fits. The Status island stands above it while one of its marks applies, and the
  extension mark stands at the address trigger's right end while the Space hosts an extension.
  Private windows replace the Spaces with a centred mask. New tabs remain available through the
  Omnibar and keyboard commands rather than a sidebar button.
- The sidebar is quiet. The address trigger is a line, not a field. It shows the page's host alone,
  without the scheme, `www.`, path, query or fragment, and keeps a port. A page with no host shows
  the last part of its path, a file's name or the name of one of Omaweb's own pages, and any other
  page its scheme. A blank page shows "search or enter address". The host and the Site information
  button before it rest in the quiet text colour, and the host turns to the text colour under the
  pointer. The button is as large as a tab row's favicon. It shows a tune glyph on a secure page, an
  open lock on plain HTTP and a warning on a certificate error. It opens Site information, and a
  click anywhere else on the line opens the Omnibar. The trigger and the Pinned tabs have no border
  at rest or under the pointer. They rest on one fill, the theme's text at 7%, 11% under the
  pointer. The active pin's wash lies over its fill. The trigger takes the focus border while it
  holds the keyboard.
- One 8 px gap separates the navigation row from the address, the address from the pins, each pin
  from the next, and the pins from the ordinary tabs. Ordinary tabs stand 4 px apart.
- Each Space has a Space colour, one of six that Omaweb owns: orange, yellow, green, teal, blue and
  violet. A theme does not choose them, and a theme's `spaces` are not read. Each is a fixed hue and
  chroma in OKLCH, and per theme only its lightness moves, until it reaches 3:1 against every ground
  a Space colour is drawn on, so it follows a theme change. Where sRGB cannot show that chroma at
  that lightness, the colour takes as much of it as sRGB can, keeping its hue. Each also keeps a 20°
  OKLCH hue gap from the theme's urgent, Private and Agent colours and from the other five: one that
  lands too near is turned just far enough to clear it, so every theme offers six. A grey accent has
  no hue to keep clear of. A new Space, the reader's or an Agent's, takes the colour fewest of the
  reader's Spaces have, the first in hue order on a tie, and taking an Agent Space over gives it one
  the same way. The reader sets any of the six in Settings' Spaces section, where each of the
  reader's Spaces offers them in hue order as small squares, the chosen one larger, and two Spaces
  may share one. There is no custom colour. The colour is part of the Space in Sync. A Space stored
  before Spaces had colours is given one at start, in footer order, and one stored as
  `bright_yellow`, `bright_green` or `bright_blue` is renamed `orange`, `teal` or `violet`. An older
  build gives a name it does not know one of its own and Sync carries that back, so the release
  notes ask readers to update every machine they sync.
- A switch at the top of Settings' Spaces section turns Space colour off. It is on by default and
  local to the machine, as the Scene choice is. With it off, the footer's squares, the Agent mark
  standing in for one of the reader's Spaces, the menu of the Spaces left out, and the Omnibar's
  Space squares and names are drawn in the muted text colour, and Settings hides the Spaces' colour
  squares. The Space on show is still the larger square and hovering a Space still names it. Agent
  Spaces are drawn as they are with colour on. Each Space keeps its colour while colour is off, and
  a new Space still takes the colour fewest Spaces have, so turning colour on shows Spaces already
  told apart.
- The footer draws each of the reader's Spaces as a small square in its colour, with no letter, and
  the Space on show as the larger square, with no plate or border around it. Agent Spaces follow as
  small Agent marks. One of the reader's Spaces with an Agent attached is drawn as the Agent mark in
  the Space's own colour, in its square's place, until the Agent leaves. Hovering a Space names it.
  The reader's Spaces come first and Agent Spaces after them, so `select-space` 1 to 9 and the Key
  labels count the reader's from 1 and an Agent making a Space never renumbers them. Taking an Agent
  Space over makes it the last of the reader's. Spaces the row has no room for are left out, last
  first, and a `+N` count in muted text says how many; nothing scrolls. The Space on show is never
  left out: it takes the last place there is room for, and the Space that stood there is counted
  instead. Pressing the count opens a menu of the Spaces left out, and each stays reachable by its
  key.
- A two-finger sideways swipe on a touchpad anywhere over the sidebar, from the navigation row to
  the footer, switches Space unless Gestures in Settings chooses otherwise; the page never counts.
  The order is the footer's, Agent Spaces and those behind the `+N` count included, and it wraps at
  both ends as `next-space` does. A swipe that would scroll a wide page to the right brings in the
  next Space, so the direction follows the reader's scroll setting. The Space's pins and tab list
  follow the fingers one pixel for one, and the neighbouring Space's own rows slide in beside them,
  cut off at the sidebar's edge: its pins, tabs, titles, favicons and split pairs, read from the
  store before the swipe starts. The navigation row and the address stay put, and the footer's
  square, the page and the page's arrival change only on commit. Released after the swipe distance,
  120 px unless the reader sets another whatever the sidebar's width, or with a flick faster than
  1000 px/s towards the neighbour, the switch commits and the slide carries on from where the
  fingers left it; otherwise the list springs back. Both settle in 240 ms. Whichever axis first
  moves 6 px owns the gesture until the fingers lift, so a diagonal scroll down the tab list never
  moves Spaces. The fingers lift at the scroll's end phase; without phases, after 120 ms with no
  movement, and a phased gesture whose end never comes is released after 1 s. A notch of a sideways
  wheel or a tilt-wheel switches one Space with the pointer's slide, and notches during the slide or
  within 200 ms after it are dropped. With reduced motion the list stays still under the fingers,
  and a swipe that passes the same threshold switches once and the Space arrives settled. Switch
  Space does nothing in a Private window, with a single Space, or while a tab is being dragged. Set
  to Back and forward or Switch tab, the list stays put under the fingers and the action runs on the
  same commit rule, in the same direction, for a notch too, in a Private window as well; only a tab
  drag stops it. Set to Nothing, the sidebar's tab list scrolls as if the swipe were not there.
- While the sidebar holds the keyboard, `j` and `k` move the Sidebar cursor through its rows, pins
  first, without changing the page. `l` or `Return` opens the row under it and focuses the page, and
  `h` returns the cursor to the tab on show. A single key the reader binds to a command takes
  precedence.
- Ordinary rows of the Space on show can be marked to act on together. `Primary` and a click adds or
  removes a row. `Shift` and a click marks the rows between the last marked row and the clicked one,
  both included; with nothing marked the range starts from the tab on show and includes it. With the
  Sidebar cursor, `v` adds or removes the row under it and `V` marks from the last marked row to the
  cursor; both are commands in the keymap (`mark-tab`, `mark-range`) and answer only while the
  sidebar holds the keyboard. Pins cannot be marked. A split's row is one row of both its tabs. The
  tab on show counts only if it was marked or a `Shift` range took it in, and marking changes
  nothing on show.
- A marked row is washed in the accent at 9%, softer than the row on show's 14%, with no bar, and a
  screen reader hears it as selected. The pointer adds nothing to a marked row, so it stays lighter
  than the row on show. Nothing moves.
- The tab menu on a marked row, when two or more tabs are marked, acts on all of them: Pin, Move to
  another Space and Close, with the count in the label. A Private window offers Close alone. The
  menu on an unmarked row acts on that row alone and leaves the marks. While the sidebar holds the
  keyboard, `x`, `m` and `p` act on the marked rows; with the keyboard on the page they act on the
  tab on show. Closing asks nothing, and every tab enters the recently closed stack, so `X` reopens
  them one at a time. If the tab on show closes, the nearest unmarked row below it comes on show, or
  else the nearest above. Moving to a Space asks about edited forms only for the tab on show, as
  moving that tab alone does, and moves the other tabs without asking. A split's tab is separated
  before it is pinned, and a split's tabs stay where they are when marked rows are dragged, as they
  do when dragged alone.
- Dragging a marked row moves every marked row, which close up at the drop point in their existing
  order. Dragging an unmarked row moves that row alone. The marks stay in both.
- Folders stand in a block between the Pinned tabs and the ordinary tabs, one level deep. A Folder's
  row is a folder glyph, drawn open while the Folder is open and shut while it is collapsed, and its
  name in the quiet text colour, with a count of its rows while collapsed. It has no chevron, since
  the glyph alone shows the state, and no colour of its own. The glyph stands where a tab's chip
  does, and the name lines up with the titles of the ordinary tabs. Its tabs are indented by one
  favicon's width. A hairline separates the block from the ordinary tabs, drawn only when both are
  there. Folders reorder within the block, and a Folder drags as a whole.
- Opening or collapsing a Folder with the pointer slides its rows open or shut and the rows below
  follow, over 160 ms. A second click turns the slide round from where it stands. The keys change a
  Folder at once, and under reduced motion every change is immediate. A drag, a Sync reload, a Space
  switch or any other change to the list lands a slide at once, so no row stays part way. A row on
  its way out takes no click, key or mark, and the tab on show stays in view.
- A Folder holds ordinary tabs and splits, a split's row counting as one. It lasts until the reader
  removes it, with tabs in it or not. A new, duplicated or reopened tab joins no Folder. Pinning a
  tab takes it out, and a popped-out tab keeps its row, with the window mark. Add split view with a
  tab outside the Folder brings both in, and separating leaves both there. Close other tabs and
  Close tabs below never touch a Folder's tabs. A Space left with only Folder tabs comes to rest and
  shows the Start page.
- The reader makes a Folder from marked tabs, from a tab's menu, or with the Omnibar's New folder
  command, which makes an empty one. New folder and Rename use the dialog Spaces use. An empty name
  is refused, and two Folders may share a name. Dropping rows on a Folder's row, open or collapsed,
  adds them at its end and leaves it as it was. Dragging moves a row in and out, a split's whole,
  and the tab move keys do too: at the end of a list a row crosses into the next list. Tabs inside
  an open Folder can be marked alongside tabs outside it. A Folder's row can't be marked.
- The menu on a Folder's row has Rename, Unload tabs, Move to Space, Close folder and Remove folder.
  Close folder asks first in the centred dialog, naming the Folder and its tab count, because the
  recently closed stack holds 25 tabs, then closes the tabs into that stack and removes the Folder.
  Remove folder asks nothing and leaves the tabs as ordinary tabs. Move to Space moves the Folder
  whole to the end of that Space's block, and logins don't follow, as with any moved tab. It asks
  about edited forms only for the tab on show, a tab in a Tab window stays behind as an ordinary
  tab, and an Agent Space is not offered.
- A tab in a Folder is never put away. Past the age "Put away unused tabs" sets, its page is
  released and its row stays, looking like any other. The page loads again when it next comes on
  show, as a restored tab does, so scroll position and form state are lost. The tabs put-away spares
  are spared this too, and with the setting Off no page is released. Unload tabs releases every page
  in the Folder except the one on show and the tabs put-away spares.
- On a Folder's row, `l`, `Return` and `Space` open or collapse it, `m` moves it to a Space, `M`
  opens its menu, and the tab move keys move it within the block. `x`, `p`, `v` and `V` do nothing
  there. The Sidebar cursor passes over a collapsed Folder's tabs and stops on its row, and next tab
  and previous tab pass over them, because its row has no page. The Omnibar and the Tab jump list
  still reach them. A collapsed Folder stays collapsed when its tab comes on show, and that one row
  shows under the Folder's row until another tab is on show. Collapsing leaves the tab on show in
  view and drops the Folder's tabs from the marks. The `select-tab` keys and the Key labels count
  what is on show, so a collapsed Folder's tabs have neither.
- A Private window has no Folders, and neither has an Agent Space until it is taken over. Agent
  verbs ignore Folders, and a tab an Agent opens joins none. A restart restores Folders, and a
  collapsed Folder stays collapsed.
- A Folder syncs as a record of its own, holding its name, position, Space and ordered tab ids. Tab
  records don't change. Records resolve by modification time, so two machines changing one Folder's
  members at once keep the newer change. Remove folder leaves the tabs as ordinary tabs on the other
  machines. Close folder closes them everywhere. A tab added on another machine before the close
  stays as an ordinary tab. If the add is newer than the close, the newer record wins, and the
  Folder stays holding only that tab. A tab id a machine doesn't have is ignored. Whether a Folder
  is collapsed, and which pages are released, stay on the machine.
- A plain click on a row, opening a row with `Space`, `l` or `Return`, a Space switch, and finishing
  a close, move or pin clear the marks. `Escape` clears them, and only the next `Escape` hands the
  keyboard back to the page. Marks are never saved or synced.
- Holding Primary on its own for 400 ms shows Key labels over the navigation row, the address
  trigger, the Spaces, the first nine tabs and an open Glance's controls, read from the live keymap.
  Releasing Primary, pressing another key, or the window losing the keyboard removes them.
- Every key the chrome shows is drawn as the website's `kbd`: a key cap 22 px tall and at least 22
  px wide with a 4 px radius, a 1 px accent border at 55% with a 3 px bottom edge, a ground of the
  accent at 10% over the plate, and the key in the accent in the mono face at weight 500 and 12 px,
  all scaled with the interface font size. A chord is a row of caps, one to a key. A Key label's cap
  keeps the ground when Primary finishes the chord it names, and is outlined without it for a key
  pressed on its own, so the difference the old filled and outlined labels made is kept. A chord on
  Primary alone is labelled by the key that finishes it, and a chord with more keys in it is
  labelled whole, with Return named Enter, the name on the key. A special key is a symbol, not a
  word: Return and Enter `↵`, the arrows `↑ ↓ ← →`, Tab `⇥`, Backspace `⌫`, Delete `⌦`, Shift `⇧`
  and Space `␣`, as a Material Symbols icon where the font carries a matching glyph and as the
  Unicode symbol in the mono face where it does not. Escape is "Esc", and Ctrl, Alt, Home, End, Page
  Up and Page Down stay words. A cap keeps the key's spoken name.
- The window title names the page and the Space on show, and a Space switch shows the Space notice
  at the top of the page. A Private window's title names neither, and it shows no notice.
- An Agent tab's row ends with an Agent mark in the Agent accent, in the place the close button
  takes on hover. A stripe in the Agent accent runs down its leading edge, and under its title the
  row names the connection and its last act. Hovering the row names the connection, says the tab
  stays rendered while attached, and shows Stop just before Close. An Agent tab's page on show is
  left untouched, with the sidebar shown or hidden. An Auxiliary window an Agent drives has a slim
  bar along its top instead, naming the connection and its last act, with Stop.
- Stop closes the Agent's whole connection, as when the Agent quits: its socket connections close,
  every tab it drives is the reader's again, its page requests are refused, and a temporary Agent
  Space it made is deleted with its Engine profile. There is no pause. Stop revokes nothing, so
  Allow agents and Space grants stay as they are and the Agent can connect again at once.
- An Agent Space shows the mark in the Agent accent while an Agent is attached and muted otherwise,
  and one of the reader's Spaces holding an Agent tab shows it in the Space's own colour. Each mark
  pulses only while one of the Agent's commands is in flight, so idle chrome draws no frames.
- The command list's Spaces group has Delete Space. It opens the delete dialog Settings' × opens,
  for the Space on show, where the reader types the Space's name. It is not offered with one Space
  left or in a Private window. `omaweb space delete` is unchanged.
- Opening an Agent Space shows a notice at the top of the page that an Agent made it, with Take over
  and Dismiss, and the Take over Space command does the same. Taking it over removes the mark and
  keeps a temporary Agent Space after its connection closes. A Private window is never an Agent's
  and shows none of these marks.
- On Linux, turning on Allow agents in Settings' agents section links the Agent skill the
  `omaweb-cli` package installs into `~/.agents/skills` and into the skills directory of each agent
  whose home exists: Claude Code, Codex, pi and Hermes. No directory is made for an agent that is
  not installed. Turning it off removes only the links that point at the packaged skill. An `omaweb`
  entry that is anything else, such as a directory or a link to a checkout, is the reader's and is
  never replaced. A reader who already had Allow agents on when Omaweb began offering the skill is
  linked once, at the first start of that version, and never again. While Allow agents is on, a
  muted caption under the switch says what the switch or a button last added, for which agent, and
  what it left alone, and an Agent setup row offers Add skill and Add MCP server. Add skill links
  the skill for an agent installed since. Add MCP server runs
  `claude mcp add -s user omaweb -- omaweb mcp` and `codex mcp add omaweb -- omaweb mcp` for
  whichever is on the `PATH`, after the agent says it has no server named `omaweb`, and is hidden
  when neither is. Turning Allow agents off leaves the registration in place.
- A tab with no address to load shows the Start page in place of a webpage, never an empty viewport.
  That covers a Space at rest and an `about:blank` the reader navigated to, and no engine is spent
  behind it. The Start page is the Omnibar at rest above the Scene's horizon, centred in the page
  area, focused, over the Scene the reader chose. The field is the website's dash:
  `min(page area width - 32 px, 720 px)` wide, its top edge 50 px above the horizon, which lies at
  half the page area's height, with a 50 px field and 16 px of padding. At rest with no results the
  panel holds the field alone, with no hint row under it, and the empty field holds only its
  placeholder and, at its right end, where Return goes. A muted `?` key cap and "shortcuts" stand in
  the page area's lower right corner, 24 px in from its edges and clear of the sidebar, while the
  Omnibar rests on the Start page with an empty field. They go once the reader types, and an Omnibar
  summoned over a page has none. `?` typed into the empty field opens the Shortcut sheet.
- Settings' interface section chooses the Scene, locally: Night road, Night sky, Game of Life,
  Vector terrain, Radar, Hyperspace, Telemetry, or None, which leaves the Omnibar over the sidebar's
  fill. It is a grid of small thumbnails, four to a row, in that order, each a still of its Scene
  drawn by the Scene itself, without the CRT glass, and None as the plain sidebar fill, each named
  under it and the chosen one marked in the accent. A click chooses, and the keyboard walks between
  them in reading order. The choice takes effect at once and survives a restart. A reader who had
  turned the road off before there was a choice arrives on None, and anyone else on Night road. A
  Private window shows the ordinary window's choice. "CRT glass over the Scene", below it, applies
  to every Scene and is offered unless None is chosen.
- A Scene fills the page area, or the one pane of a split it stands in, and is never drawn under the
  sidebar, which stands on its own fill as it does with None. It is drawn at the page area's size,
  centred on it; the road has the composition the website draws in a viewport of that size. With the
  sidebar hidden the page area is the whole window. A Scene moves only while the Start page is on
  show and the window is on screen and holds the keyboard.
- The CRT glass shows a Scene as an old screen. The road, the night sky and Game of Life are raster
  Scenes, drawn by the beam with one line to each of the Scene's rows, every line as wide as the
  beam half way between its narrowest and widest, as the website's glass draws it. Telemetry is a
  raster Scene too, taken at the display's own pixels, so its lines stand 6 device pixels apart
  rather than one to each row. A phosphor mask of red, green and blue stripes, each one device pixel
  wide, lies over the picture, and a band rolls down it. The vector terrain, the radar and
  hyperspace are vector Scenes: a vector screen traced its lines with the beam and had no raster, so
  they have no scanlines, mask or band. While a vector Scene moves its lines leave a fading trail,
  and under reduced motion they leave none. Every Scene has a halation, a wide, faint glow around
  its bright parts: light scattered in the faceplate, the same width on every Scene. Every Scene
  also has a bloom, darker corners and a faint flicker. With the glass off, a Scene is its plain
  pixels.
- Every Scene is graded toward a second theme hue, as a sunset: its bright parts take the hue at
  their own brightness, more of them lower in the frame, so a Scene drawn in the accent has a second
  colour in it. The hue is the theme's syntax keyword colour, and follows a live theme change. Where
  that colour's hue is within about 30 degrees of the accent's, or it is nearly grey, the hue is the
  accent's turned half way round, at the theme's tint. The grade is drawn with the CRT glass off
  too. A Private window's Scene has no grade.
- The road is drawn from the palette and follows a live theme change: a horizon and a banded sun,
  mountains falling to where the road runs out, a star field, the road from the bottom edge toward
  the horizon and lane marks drifting toward the reader. It is shown as a pixel display in the
  accent, dithered, graded toward the second hue lower in the frame. The road is always night: a
  light theme's night is drawn from its dark text. A Private window's road has its lights off, with
  no sun, stars, lane marks or posts.
- The night sky is drawn from the palette in the same way and follows a live theme change, and it is
  always night, a light theme's night drawn from its dark text. A dark planet rises from the bottom,
  after Navigator's globe: its face from the palette's dark, a thin glow in the palette along its
  curved limb. The planet stands low, its top, the glow included, about a third of the way from the
  resting Omnibar's bottom edge to the bottom of the page area, so it falls with the window's
  height. Its curve shows whole, and the Shortcut sheet's cue in the lower right corner stands on
  its face: where a third of the way would take the limb's ends that low, the planet stands higher,
  never closer to the Omnibar than a small gap. The Omnibar keeps the place it has over the road.
  The limb's glow pulses on a slow sine of about five seconds, down to about 60% of its peak and
  back, its reach the same throughout. Over the planet a still star field. Now and then comets and
  shooting stars fall as in Navigator's throbber, from the upper right toward the lower left about
  25 degrees below the horizontal, one first and then up to three in the sky at once, with quiet
  stretches of about ten seconds between them. Each head is white in a glow of the accent lifted
  toward white, its tail a streak that tapers and fades into the sky, and each falls until it goes
  out behind the limb. About one in three is steered past the resting Omnibar's lower right corner,
  its glow 16 px off the panel, so that its light catches the rim. None pops into view: each fades
  in where it starts, and one already part way across when the sky is shown afresh, after the clock
  jumps or the window changes size, stays out of sight. There is no mark: the Omnibar is the one
  thing in the middle. A comet passing near the field briefly catches the Omnibar's rim; with
  several in the sky, the one whose light falls nearest it does. About every 30 seconds, never while
  another comet is in the sky, a larger comet with a longer tail comes in from the right edge and
  passes the resting Omnibar's right end close enough to catch its rim, its glow never within 16 px
  of the panel. Each one comes in at a place and an angle of its own, 20 to 32 degrees below the
  horizontal. It sweeps down and left across the planet's face in front of it and leaves through the
  bottom edge, clear of the cue. In a window taller than it is wide it falls more steeply, up to 60
  degrees, so that it still catches the rim and leaves through the bottom. As it passes the face and
  the glow brighten, and its trail fades over about two seconds. On commit stars fall thick and fast
  as streaks, down the same diagonal, until the page paints, then the page takes over as it does
  from the road. The pulse runs on through a commit, and no comet falls in front of the planet in a
  moment the streaks fall in. Reduced motion holds one frame: the star field, one comet part way
  down its run, and the glow still at its peak, with no glint and no comet in front of the planet. A
  Private window's sky has its lights out: the planet and its limb stay, with no glow, stars, comets
  or glint, even on commit.
- The Game of Life is Conway's, drawn from the palette in the same way and always night, a light
  theme's ground drawn from its dark text. Each cell is one of the Scene's square pixels, and the
  board wraps at its edges. Live cells are the accent, and a cell that has just died leaves a short
  trail, dimmer for each generation since. At rest the board moves about eight generations a second.
  Random soups fed by a glider gun or two keep it alive, a gun on a small board and two on a page
  area's, and it is seeded again when it dies out or stalls, and for a new size. On commit
  generations run flat out, one a frame, until the page paints, then the page takes over as it does
  from the road. It casts no light on the Omnibar. Reduced motion holds a board with a few gliders
  mid-flight, each with its trail. Its thumbnail shows that board twice as close as the other
  Scenes' thumbnails, so the gliders read at that size. A Private window's board is frozen, its
  cells dimmed and without trails, even on commit.
- The vector terrain is after Battlezone and the vector arcade games, drawn from the palette in the
  same way and always night. Wireframe mountains stand on a horizon below the Omnibar, no peak
  higher than a small gap below it, as the sky's planet, and each hides what stands behind it. A
  perspective grid lies on the ground before them, and a wireframe crescent moon hangs low in the
  sky beside the Omnibar, or just above it where the page area has no room beside it. Its lines are
  thin, the mountains and the grid in the accent, the farther ridge dimmer, the moon in the theme's
  light, each with a vector monitor's glow. At rest the ridges drift by in slow parallax, the nearer
  faster, and the grid holds still. On commit the grid's lines rush toward the reader while the
  mountains hold the horizon, until the page paints, then the page takes over as it does from the
  road. It casts no light on the Omnibar. Reduced motion holds one frame of the mountains, the grid
  and the moon. A Private window's terrain is the wireframe alone, its lines the theme's light
  dimmed, with no moon and no glow, and it holds still, even on commit.
- The radar is after a plan-position display, drawn from the palette in the same way and always
  night. The whole page area is its face, with faint range rings and spokes running out past its
  edges from a centre behind the Omnibar's field. A phosphor sweep in the accent turns clockwise
  from there once every six seconds, with about two seconds of afterglow behind the beam. Each open
  tab in the Space has a blip at a bearing a scatter of its site gives, between the Omnibar and the
  page area's edge, so a tab's blip stays put while others open and close and none stands behind the
  Omnibar; the sweep lights it as it passes and it fades with the afterglow. The picker's thumbnail,
  with no Space behind it, shows a few blips all the same. The sweep faintly catches the Omnibar's
  rim where the beam leaves the field, so the light rides round the rim as it turns. On commit the
  sweep spins fast, and a new blip for the page being opened brightens where its tab's blip will
  stand, until the page paints, then the page takes over as it does from the road. Reduced motion
  holds the sweep at one bearing with its afterglow, and the tabs' blips lit. A Private window's
  radar is the sweep, the rings and the spokes alone, its lines the theme's light dimmed, with no
  blips, no glow and no light on the rim, and it holds still, even on commit.
- Hyperspace is the view out of a cockpit window, drawn from the palette in the same way and always
  night. A deep star field drifts slowly toward the reader from a centre behind the Omnibar's field,
  over a faint nebula in the accent. On commit the stars stretch into long streaks from that centre
  and rush past until the page paints, and the streaks hold while the page replaces the Scene, with
  no tunnel and no collapse back to stars. It casts no light on the Omnibar. It is an homage to an
  effect, not to a film: there is no logo, opening crawl, ship or film's name. Reduced motion holds
  the stars and the nebula still, with no streaks. A Private window's hyperspace is the nebula
  alone, very dim and in the theme's light, with no stars and no jump, even on commit.
- Telemetry is a retro-futuristic CRT dashboard of live readings around the resting Omnibar, edge to
  edge, in the theme's colours and under the same CRT glass. Over the Omnibar stand a chart of the
  CPU over five minutes with a square per core lit by its load, a chart of the network's traffic
  down as bars and up as a line, and between them a two-by-two cluster of gauges for the CPU,
  memory, down and up, each a 40-segment scale with a marker at the value and, for the CPU, one at
  the five minutes' peak. Under the Omnibar is a row of large figures: CPU, down, up, memory in use,
  requests blocked (a minute's and in all, with the host refused most), battery, swap and Omaweb's
  own memory. Under those are sections for memory and swap as donuts, power as a chart of watts with
  the charge as a line, the pages loaded in each hour of today, and Omaweb's memory per Space as
  bars on one scale. Every reading is real and local, the machine's from `/proc` and `/sys` as
  Omarchy's bar reads them, with no network request. CPU and network are read four times a second
  and the rest once, and the last five minutes are kept in memory, never on disk, while Telemetry is
  chosen, so a new tab's graphs are full. A rate's unit, kB/s or MB/s and never B/s, is chosen once
  per series from its peak. Gauges, donuts and squares glide to each reading. The text is the
  desktop's monospace at medium weight, Large (22 and 32 px) by default or Small (18 and 26 px), and
  the picture is taken at the display's own pixels with the scanlines 6 device pixels apart. The
  modules can't be clicked: the Omnibar stays the one thing on the page that takes focus. Downloads
  show only while one runs, and power only where there is a battery.
- Under the Scene choice, while Telemetry is chosen, Settings offers its text size and a switch for
  each module: CPU, network, memory and swap, requests blocked, downloads, battery, pages today and
  memory per Space. A module turned off is gone wherever it would stand.
- A small page area, a narrow window or one pane of a split, keeps the Omnibar and drops whole
  Telemetry blocks rather than squeezing them. Over the Omnibar the gauges go first, then the
  network chart, then the CPU chart. The figures keep as many as fit, the earlier modules first. The
  sections go last first: memory per Space, pages, power, then memory.
- A Private window's Telemetry is unlit and shows its own downloads and refused requests and the
  machine's readings, and nothing from History or other Spaces: no pages today and no memory per
  Space.
- On commit the lane marks speed up and the road keeps driving until the page first paints, then the
  page takes over. After two seconds the road hands over to the page loading indicator. A load
  error, an HTTPS-only page or a certificate error ends it at once.
- A Space at rest, one whose only ordinary tab is blank, also lists no ordinary tab row. Any other
  blank tab is a tab in its own right and keeps its row, its close button, and the engine a page's
  new-window request was handed to.
- A Glance is one accent-bordered panel the page area's full height, between margins of 12% of its
  width, grown out of the link that asked for it and retreating into it when it closes. The page
  beneath stands back and is dimmed, not blurred. Its controls are buttons in a column beside the
  panel's top corner, on a plate of the panel's ground with a 1 px border in the separator colour
  and a 3 px radius, so they read over a white page and a black one alike: close, Open as tab, back,
  forward and reload. Back and forward are disabled where the Glance has no history that way, and
  Open as tab is hidden for an extension's popup. The controls arrive and go with the panel and fade
  early as the Glance is kept. Open as tab grows the panel's width into the page area, then the page
  is a tab listed right after the one it came from, its row lit for a moment; with reduced motion it
  is a cut. It takes the opener's engine profile, so logins hold, and its visits enter the Space's
  history. It is not a tab: the outline does not list it, the session store and the Sync projection
  do not carry it, and the address trigger, find bar and prompt bars keep answering for the tab
  beneath. `back`, `forward`, `reload` and `reload-bypassing-cache` act on the Glance's page while
  it is open, from keys, the command scope and its controls, and leave the tab's page where it was;
  back with no Glance history does nothing. It ends with `Escape` from its page, its close button, a
  click outside its panel, the close-tab command, and anything that changes the tab on show: a tab
  or Space switch, the tab closing, settings or history opening. `Primary+Shift+Return` or the Open
  as tab button makes it an ordinary tab after the tab it stood over, keeping its engine and so its
  history, scroll and form state. A new-tab request from inside a Glance opens a tab, which ends the
  Glance; a second request from the page beneath replaces it. Settings' interface section turns the
  Glance off, locally.
- `Alt+K` from a Glance's page moves the keyboard into its controls, where the Sidebar cursor marks
  the button holding it. `Tab`, `Shift+Tab` and the up and down arrows walk the buttons that can be
  pressed, `Tab` going round the ends, and `Return` or `Space` presses one. `Alt+J` or `Escape`
  returns the keyboard to the Glance's page. Holding Primary labels the controls beside each button,
  Open as tab with the whole of its chord: the caps Ctrl, Shift and Enter. A label that would run
  past the window beside its button stands on the panel's side of it, over the edge of the page. A
  chord on `Return` is answered from the keypad's `Enter` too.
- The Shortcut sheet lists the browser commands and the keys that run them, read from the live
  keymap so it cannot promise a key the window does not answer. The Keyboard shortcuts command
  summons it, from the Omnibar or with `Primary+/` and `?`, over a page or over the Start page,
  where `?` typed into the empty field summons it. It closes with `Escape` or its close button.
- An Omaweb surface that takes the whole page area, the Shortcut sheet and the settings page, blurs
  the page beneath it rather than sealing it off, so the reader can still see the place they left
  without being asked to read a webpage through it. It takes the sidebar's colour but its own
  semantic opacity: the sidebar is read against the desktop, and a sheet is read against a page
  whose contrast is unknown, so at the sidebar's value a dark page shows through as nothing. Where
  there is no page to blur, as in a Space at rest, the surface takes the sidebar's translucency
  instead, which is the reader's Sidebar opacity where they set one, and the desktop behind it is
  left to the window system, which blurs it or not exactly as it does behind the sidebar.
- A bar at the top of the page, a page question or a page prompt, keeps its translucent ground and
  blurs the page under that ground, so the page shows through as colour and shape but its text
  cannot be read against the bar's.
- Tabs can show site favicons or a two-character host code. The reader can turn favicons off and can
  choose whether favicon artwork is recoloured to the host-derived tint. With favicons off, the host
  code is drawn in the colour of the site's own favicon, and in a neutral colour where the favicon
  has none to give. Pinned-tab icons are larger than ordinary-tab icons.
- A tab's favicon is the icon its loaded page reports. Each Space stores the icon each page showed
  in its own database, by address and site, and a tab whose page has not loaded, after a restart, in
  a new window or before its page reports an icon, shows the stored icon for its address, or else
  the newest one for its site. The lookup runs off the interface thread, and the host code shows
  while it is pending. A site the Space has never loaded keeps its host code. A Private window keeps
  its pages' icons in memory for that window alone and never reads a Space's.
- Browser chrome does not occupy a toolbar above the webpage. The webpage uses the full height
  beside the sidebar. While the sidebar is hidden, nothing is drawn over the page in its place: the
  sidebar comes back by peeking at its edge of the window or by its keys.
- The sidebar stands against the window's left edge until the reader chooses the right one under
  Sidebar side in Settings' interface section. The choice moves the sidebar, its seam and resize
  handle, the page beside it, and the edge it hides toward and peeks from at once, and it survives a
  restart. The find bar stands across the page from the sidebar's side.
- `Primary+B` hides the sidebar entirely. In that chromeless state the page keeps the whole window.
  Hiding or showing the sidebar eases the seam and the page travels with it, keeping one width for
  the whole movement: the page lays out once rather than at every width the seam crosses, and the
  sidebar's rows keep their own width as it goes.
- The chrome moves what the pointer did and settles what a key did. A click, a drag or a tap that
  hides or shows the sidebar, switches Space or tab, or opens or closes the Omnibar eases there, so
  the eye can follow where something went. The same action from a key binding, from the keymap or
  from the Omnibar's command scope, a clicked command row included, arrives in its settled state in
  the frame it was asked for. Every other eased transition of the chrome follows the same rule: the
  sheets, the panels, the Glance and the page's nudge. Motion that tells the reader something moves
  for both: the Space notice naming the Space they landed in, and an Agent mark's pulse while one of
  its commands is in flight. Omaweb offers no setting of its own for any of this.
- The desktop's reduced-motion preference stills the chrome whatever started it. Omaweb follows four
  sources, and any one asking for reduced motion is enough: the desktop portal's
  `org.freedesktop.appearance` `reduced-motion`, Hyprland's `animations:enabled` read when the
  browser starts and again on each config reload, GNOME's `org.gnome.desktop.interface`
  `enable-animations` through the same portal, and macOS's Reduce motion. Under it the sidebar, a
  peek, a Space, a tab, the Omnibar, sheets and panels arrive settled, the Space notice appears and
  goes where it stands, the page loading indicator holds still, a busy Agent mark is held dim
  instead of pulsing, and a button or a toggle changes state without a fade or a slide.
- The size Omaweb's own type is drawn at is the theme's times the Desktop text scaling until the
  reader sets it, rounded to a whole pixel and held within the supported range. Settings' interface
  section steps it up and down a pixel at a time within that range and resets it, the change reaches
  every Omaweb surface at once, Private windows included, and it survives a restart. Reset removes
  the override, so a theme switch or a change of the desktop's text scaling changes the size only
  while no override stands. A page and its zoom are not changed by it. The control names its value,
  its default and its actions to accessibility tools.
- Every page is drawn at the Page scale times its tab's zoom. The Page scale is the Desktop text
  scaling, read from the desktop's settings portal and followed while Omaweb runs, until the reader
  sets one; where no portal answers it is 100%. Settings' interface section has a Page scale control
  in a pages group above the page fonts, from 50% to 200% in steps of 10%. While unset it shows the
  desktop's value, which may fall between steps ("136%, from the desktop"), and the first step lands
  on one; reset follows the desktop again. The value is kept as `page-scale` in `settings.json`,
  absent while it follows the desktop, and an edit of the file applies at once. It reaches every
  Space and Private window, Tab windows, Glances, Auxiliary windows, extension popups, and frozen or
  retained pages when they are shown again, without a reload. The Start page and Scenes are Omaweb's
  own surfaces and follow the interface font size instead.
- A page's fonts are the engine's own until the reader names one. The same section's page fonts
  group offers a standard family, a fixed-width family, a default size and a minimum size, each
  showing the engine's own value while unset and returning to it on reset. Families are chosen from
  the fonts the host has, the fixed-width slot offers the interface's own family beside them, and a
  chosen family the host has since lost reads as the engine's again. A page that names no family is
  drawn in the chosen one; a page that names a size under the minimum is drawn at the minimum, and
  the Page scale and a tab's zoom multiply that. The values apply to every Space and Private window,
  reach open pages without a reload, and survive a restart. A page's own declarations are never
  overridden. The controls name their value, their default and their actions to accessibility tools.
- A page is told the Browser theme's colour scheme: `matchMedia('(prefers-color-scheme: dark)')`
  matches, and a page that declares `color-scheme: light dark` is drawn dark, when the theme's
  window colour is below half lightness, and neither does otherwise. This holds whatever the
  desktop's Qt platform theme says, Omarchy 4.6's `qtengine` included, which drops Qt's request
  (#1003). It reaches every page, extension window and inspector, and a theme change reaches open
  pages without a reload.
- A page with no dark theme of its own stays bright under a dark Browser theme, and Page darkening
  draws it dark. Settings' interface section has a "Darken pages with no dark theme" switch in the
  pages group, above the page fonts. It is off by default, it does not follow the Browser theme, and
  it is `"darken-pages"` in `settings.json`, so an edit of the file applies at once and Sync carries
  it with the group's other settings. It reaches every Space and Private window.

  The engine darkens each colour by the role it plays, toward a ground colour and a text colour, as
  a designed dark theme would draw the page rather than with its lightness inverted. Under a dark
  Browser theme the two are the theme's own background and foreground, so a darkened page matches
  the chrome around it, and a Private window's pages land on the theme its chrome is drawn in. A
  light Browser theme's background is not dark, so its pages land on `#181a1b` and `#e8e6e3`. A
  theme is dark when its window colour is below half lightness, the rule that sets the colour scheme
  the engine is handed. A theme change reaches an open darkened page at once, with no reload. Every
  background is mapped, with no threshold, so nothing light is left: with no theme given, white
  becomes `#181a1b`, `#f5f5f5` becomes `#1e2021`, `#d0d0d0` becomes `#333739` and a `#cccccc` or
  `#d4d4d8` element becomes `#35393b` or `#2f3335`. A dark colour stays dark, `#18181b` becoming
  `#131516`, and a brand colour keeps its hue, `#0b63ce` becoming `#094fa5`. Text is drawn light,
  `#222` as `#d3cfc9` and `#eee` as `#dddad6`, and at least 4.5:1 against its own background, or the
  ground where it has none. Borders become mid to dark lines, black as `#8c8273` and `#ddd` as
  `#3a3e41`. A grey takes the hue of the colour it is drawn toward. A gradient stop takes a
  background's mapping. An SVG colour takes a background's when it is light and text's when it is
  dark, so a white shape becomes the ground and a black logo or icon `#e8e6e3`. Images are left
  alone but for an icon the engine reads as one, which is inverted as before. The mappings are Dark
  Reader's colour functions, carried in Omaweb's engine (villekivela/omaweb-qtwebengine-patches#40);
  the engine starts with them asked for, and the two colours are each page's.

  A page whose own ground is already dark is left as written. The shell's wish stays the reader's:
  `darkenPage` is true while the switch is on and the site is not turned off, and the adapter
  darkens the page only while the page does not bring its own dark ground, so an app whose dark
  theme is a class its script sets, with no `color-scheme`, keeps its deliberately light parts, such
  as Tailwind's zinc-300 `#d4d4d8`, which the engine would invert. The page reports its ground as
  the reader sees it: the colour most of the window is drawn on. It reads a grid of 5 by 5 points
  across the window, each the first opaque background at or above whatever is drawn there, or the
  canvas, and the ground is the middle one of the 25 by brightness. A translucent background, such
  as a modal's backdrop of `rgba(0,0,0,.6)`, is see-through and is not the ground, so a dialog
  opened over a white page does not make it dark. A few points of the 25 do not decide it: a white
  page with a dark header and footer, or with a full-height dark rail, stays darkened, and a dark
  page with a white card in the middle or a light sidebar is left as written. A theme on the body
  and one on a wrapper element with a transparent body are both found. A colour in any space is read
  as the colour it is: the computed style of a modern colour comes back in its own space, space
  separated, as `oklch(0.21 0.006 285.9)`, `lab(...)`, `color(srgb ...)` and what `color-mix()`
  makes, which is how Tailwind v4's palette is written, so the page script has a one-pixel canvas
  draw it and reads the pixel, once per colour string, and the ground it reports for the cover is
  plain `rgb()` in every case. A colour it cannot read counts as nothing and the search goes on up
  the tree, and nothing it reads can stop the report. The page is dark when that ground's
  brightness, `0.299 R + 0.587 G + 0.114 B`, is at or below 205. Measured against 17 grounds from
  `#09090b` to `#ffffff`, with `#222` and `#eee` text and a `#d4d4d8` element on each, a ground at
  or below 205, `#cccccc` among them, is left as written with its text and element; above it
  `#d0d0d0` becomes `#333739`, `#eeeeee` `#222426`, `#fafafa` `#1b1d1e` and white `#181a1b`, with
  the text `#d3cfc9` and `#dddad6` and the element `#2f3335` on each. A page is darkened while it is
  not dark, so each document starts darkened, from the moment its load starts and before it exists,
  and no white shows; darkening stops once its ground reads dark. The ground is read again when any
  attribute or the tree of the page changes, when a style sheet loads, and when the page is shown
  again from the back-forward cache, so a theme set by script after load, a style sheet that arrives
  late, as an app's `media=print` sheet with an `onload` that sets `media=all` does, and a switch in
  either direction are followed. A route inside the document, a hash or `history.pushState`, starts
  no load and keeps the page as it is. None of this runs while darkening is not wanted: the watch
  for a document starts when the document is made with darkening on, or when it goes on for an open
  page, and stops when it goes off, so a reader with the setting off, which is the default, pays for
  no observer, timer or reading of styles. A rule inserted only through the CSSOM is not seen. A
  page that is dark over most of the window and light in a large part of it is released, and one
  that is white over most of it and dark in a large part is darkened: the middle of the 25 points is
  the cut. A switch from a dark theme to a white light one shows the page as written for the wait
  before it is darkened again, measured at about 100 ms.

  What a page with a dark theme behind `prefers-color-scheme` gets was measured under the dark
  colour scheme Omaweb hands the engine with a dark Browser theme, with the switch off and on,
  reading `matchMedia('(prefers-color-scheme: dark)')` as dark each time. A page whose dark theme
  sits behind `@media (prefers-color-scheme: dark)`, with or without `color-scheme: light dark`,
  keeps its dark ground, and with the rule above its light parts too, a `#d4d4d8` element drawn as
  `#d4d4d8`. Before that rule a page without `color-scheme` had that element inverted to `#3b3b3e`,
  and one with `light dark` did not. A page that declares `color-scheme: dark` is left alone. A page
  that declares `light dark` and brings no dark colours of its own is not darkened under a dark
  scheme, though a light scheme darkens it, so it stays as bright as it was written. A page that
  answers nothing is darkened. The cover that stands in for a page while a returned window waits for
  its first frame is the page's ground as it is drawn: the reported ground through the engine's
  background mapping while the page is darkened, and the page's own ground while it is left as
  written. The setting applies to a page already open, with no reload. Pages of an engine that
  cannot darken are drawn as written: the engine contract's `darkenPage` is ignored and its
  capabilities lack `PageDarkening`, which Ladybird's do, so Settings says "This engine cannot
  darken a page" beside the switch and Site information offers no row.

- Site information turns darkening off for one site while the switch is on. The row reads "Darken
  acme.com", a switch, with a muted line under it, "Pages with no dark theme, in this Space". The
  site is the page's registrable domain, as the Link rule row reads it. An http or https address
  with no registrable domain, such as `localhost` or an IP address, is a site by its host and port,
  with the scheme's default port left out, so the row reads "Darken localhost:3000" and
  `localhost:3000` and `localhost:4000` are two sites. The row is absent while the switch is off, on
  Omaweb's own pages and files, and when the engine cannot darken. A site's off choice belongs to
  its Space: another Space darkens the site still, and the choice is kept with the Space's other
  site permissions under the pattern `*.acme.com`, so Sync, which carries settings and no site
  permissions, never sees it, deleting the Space deletes it, and Clear browsing data's site
  permissions clear it. A Private window keeps it in memory for the shared session, and a new
  session starts without it. Turning a site off or on applies to its open tabs in that Space at
  once, not on their next reload, because the engine restyles a page already showing when the
  setting changes; a tab of the site in another Space is not touched.
- A page that asks for a window, as many sign-ins do, is darkened as a tab's page is. The Auxiliary
  window's page is dark from its first document, an `about:blank` for a popup, by the opener's
  Space, and then follows its own address, the switch and the site's choice, by the same rule as a
  tab. It is darkened toward the colours the opener's page is, which in a Private window are the
  ones its chrome is drawn in: the window is given the opener's palette, so a page in it that asks
  for the palette is given it too. An Agent's window is an Auxiliary window and follows it too,
  since the setting is the browser's.
- A page that is darkened is never covered in white. When a window returns, the page area is covered
  in the page's colour until the page has drawn again, and `getComputedStyle` reads a darkened
  page's ground as the white it is written in, so with Page darkening the cover is that colour
  through the background mapping the engine draws it with: white is the darkening ground exactly.
  The white a page without a ground is written against is drawn dark as well, since the engine
  darkens it.
- A reader restyles a site with their own CSS, a Site style: one file per host in `styles/` in the
  configuration directory. `github.com.css` styles github.com and every host under it, as a Link
  rule's `*.github.com` matches, and a file for a narrower host, such as `gist.github.com.css`,
  applies after it, so its rule wins a tie. A host is written as the reader reads it or as the DNS
  does, and either matches. A file names no path, because a file name cannot hold one. Only
  `<host>.css` is read: an editor's backup, a hidden file and a directory are left alone. The sheet
  is in the page before the page renders, constructed as the cosmetic sheet is, so a page whose
  policy refuses inline style takes it, and it comes after the page's own sheets, so the reader's
  rule wins a tie with the page's. An IP address takes its own file alone, since its last numbers
  are no domain, and an IPv6 address has none, because Qt reads a path that starts with a colon as
  one of its resources. It applies in the reader's Spaces, in Private windows and in a window a page
  opens, and with Content blocking off for the site, since a style is the reader's and not the
  blocker's. It does not apply in an Agent Space, so an Agent reads a page as the site serves it; a
  Space the reader takes over takes the styles at once. Saving a file restyles the site's open pages
  without a reload, whether the editor writes in place or renames a new file over the old, and so
  does removing one, and a page loading as the file is saved takes the saved one. It styles the
  page's own document, not a frame from another site in it. Sync carries the files, a removal
  included. A style a machine had before it first synced is kept over the repository's copy of the
  same name, and a style edited on one machine and removed on another is kept with the edit. Two
  machines that edit one style before either syncs keep one of the two edits, as they do for any
  synced file.
- The Site style panel writes a site's style from inside Omaweb. "Style this site" in the page menu
  and in the Omnibar, and `Primary+Shift+S`, a command the reader can rebind, toggle it. It docks
  opposite the sidebar, 400 pixels wide, on the right or on the left when the sidebar is on the
  right, and the page narrows beside it. It stays open across navigation and tab switches and
  follows the page on show, takes the keyboard when it opens, and is a region `Alt+H` and `Alt+L`
  move to. It opens in the reader's Spaces and Private windows, whose edits write the same files,
  and is not offered in an Agent Space, or for a page with no site a style can be written for: a
  Start page, or an IPv6 address, which cannot name a file. A panel already open says so there.
- The panel's host picker lists the page's host and each host above it that is still the site, and
  says which already have a file. It writes the registrable site, `github.com` for
  `gist.github.com`, unless the reader picks a narrower host, which stays picked on the site's pages
  under it while the panel stands. An IP address and a name with no public suffix are their own
  site.
- The panel's editor is monospace CSS, coloured by comment, selector, property and value. Typing
  restyles the site's pages at once, and the file is written 400 milliseconds after the typing
  pauses, or when the browser quits, so the reader's own editor, the live reload and Sync see one
  save. A note beside Open in editor says whether the typing is saved yet. Open in editor writes the
  file if it has none and opens it with `omarchy-launch-editor`, or the desktop's handler without
  Omarchy. An edit made to the file elsewhere shows in the panel. A save from outside, by the
  reader's editor or by Sync, while the typing waits for its pause is kept and replaces the typing
  in the panel rather than being written over.
- Pick an element to hide starts the picker on the page on show. Hover highlights an element, and a
  click picks it, and neither the click nor the picker's keys reach the page's elements. The page
  cannot reach the picker's code, but it can see the highlight in its document, and a listener the
  page put on the window to capture events first hears them before the picker does. While picking,
  `Up` and `Down` move to the parent and back to the child, `Left` and `Right` to the siblings, `[`
  and `]` narrow and widen, `Enter` hides and `Escape` stops. The panel shows the selector,
  editable, how many elements it matches on the page, and a slider from this element to all related
  ones that takes `Left`, `Right`, `[` and `]` too. A selector prefers a stable id, then classes and
  attributes that a build tool did not generate, and uses `:nth-child` only where nothing else tells
  the element from its siblings. The picker stops with the panel, the tab and the document.
- A hidden element is an ordinary rule in the site's file, on a line of its own at the end:
  `/* Hidden by Omaweb */ <selector> { display: none !important; }`. The panel reads those lines
  back and lists each with how many elements it hides on the page, a preview that draws the page
  without it and outlines what it hides, and an undo that takes out that line alone. No line the
  reader wrote is rewritten. A selector that would close the rule, start another, open a comment or
  a string, or run onto another line is refused, typed or picked, and a tag name a page made up is
  escaped. Hiding what is hidden already adds no second line.
- A Site style can be switched off in the panel or in Settings. Off is kept in `settings.json` as
  `"site-styles": {"<host>": false}`, so it syncs and the file stays as it is.
- Settings has a Site styles section after Content blocking that lists every style by host, with how
  long it is, how many elements it hides, its switch, Edit and Remove, and opens the styles folder.
  Edit opens the panel on that host over a page of it, or the file in the reader's editor where no
  page of the host is open. Remove deletes the file and its switch.
- The sidebar's width belongs to the reader. The seam between it and the page drags, and
  `Primary+Shift+]` and `Primary+Shift+[` move that same seam from the keyboard, so a resize never
  depends on a pointer. The width is clamped so a tab row stays readable and the page keeps at least
  half the window; `Primary+Shift+B` returns it to the default. It survives a restart. A Private
  window neither reads nor records it.
- A drag on the sidebar's navigation strip or on the outline's empty space below and around its rows
  moves the window. A drag on a row still reorders it.
- `Primary+E` moves the keyboard into the outline, landing on the row the reader is already reading,
  and `Escape` or `Primary+Shift+E` hands it back to the page. Focusing a hidden outline shows it
  first.
- `Alt+H`, `Alt+J`, `Alt+K` and `Alt+L` move the keyboard left, down, up and right between the
  regions on screen: the outline, the page area, which is a pane at a time while a split is on show,
  and the Developer tools dock. A region that is hidden is skipped rather than shown, and a move
  with nothing in that direction leaves the keyboard where it is. While a Glance holds the keyboard,
  `Alt+K` and `Alt+J` move it between the Glance's controls and page instead.
- In Settings, an unhandled letter selects the next section whose name begins with it and moves the
  keyboard onto that name in the rail. Repeated presses cycle through matching sections. A field
  keeps the letters typed into it.
- In the Settings rail, `Up` and `Down` select the previous and next section, `Home` and `End` the
  first and last, and each shows the section from its top. The rail ends there rather than wrapping.
  The rail is one stop in the `Tab` order: `Tab` goes from it into the section on show, and
  `Shift+Tab` comes back to that section's name. The name the keyboard is on draws the kit's focus
  box while the keyboard is there, and the current section keeps its accent.
- The Site information button rides inline in the address trigger and opens Site information at its
  top. The trigger shows no blocked-request count: the card shows it, and its blocked tile opens the
  list.
- Clicking the sidebar's current-address trigger or pressing `Primary+L` opens the Omnibar for the
  current tab. The Omnibar has one place whatever it opens over: centred in the page area with its
  top edge 50 px above the Start page's horizon, where a new tab shows it. Its rows grow down from
  the field and never move it; a short page area lists fewer rows at a time instead.
- The Omnibar field is drawn as the website's dash: the Omaweb mark as its prompt in the palette's
  accent, drawn 32 px across as the website draws it, the typed text and a blinking block caret, and
  a `→` go mark that commits as `Return` does. In command scope the mark gives way to `:`. The field
  asks "Where to?", as the website's does, for a new tab too, since the label at its right end says
  "New Tab". While the field is empty at rest, the placeholder is followed by a gap, a `?` key cap
  and "shortcuts" in the muted text, the way to the Shortcut sheet, which `?` typed into the empty
  field opens; both go with the placeholder once the reader types. Command scope and an engine
  keyword keep their own prompts. The label at the field's right end, before the arrow, says where
  Return goes: "This Tab", "New Tab" or "Command", muted and at the size of the rows' own labels, in
  title case in English and as plain words in Finnish. A screen reader hears what the field takes,
  "Address, search, tabs and Spaces", rather than the prompt. The typed text and the caret carry no
  glow, rim light, blur or shadow, and the text clears 4.5:1 against the field's glass in every
  theme, over the darkest and the lightest the road can put behind it. Over the road the glass blurs
  it heavily under a nearly opaque tint of the overlay, so the rows read cleanly, and over a page it
  blurs the page. The sun's light on the field's edge is drawn at half the website's strength.
- `Primary+T` and `t` over a page open the Omnibar over it, as `Primary+L` does, with an empty field
  and "New Tab" at its right end. The page stays under the Omnibar's glass. Omaweb creates the tab
  only after the user commits a destination, and `Return` opens it in that new tab. Choosing an open
  tab switches to that tab and creates none. `Escape` closes the Omnibar and leaves the page where
  it was. In a split the Omnibar opens over both panes.
- "New tab shows the Start page", a switch in Settings' interface section beside "Scene on the Start
  page", is off by default, for a reader upgrading too. It is `"new-tab-start-page"` in
  `settings.json`, and Sync carries it. With it on, `Primary+T` and `t` show the Start page in place
  of the page on show instead, and the tab is created on commit in the same way.
- Where there is no page to show, such as a Space at rest or after the last tab closes, the Start
  page shows whatever the setting says, and `Primary+T` and `t` focus its Omnibar. `Escape` on a
  Start page shown for a new tab brings back the page that was on show; in a Space at rest it
  releases the field instead: the caret goes, the field is drawn unfocused and the keyboard is the
  browser's, so every bare key of the key map works as over a page, and `o`, `Primary+L` or a click
  on the field give the field back. In a split the Start page covers both panes, where the committed
  tab lands, and `Escape` brings the split back. While the Start page is on show, `Primary+L` and
  `o` focus its Omnibar.
- The sidebar's tab list ends in a "+ New tab" row, so a new tab opens from the pointer as well as
  from `Primary+T`, `t` and the command list. The row sits after the last tab, after the whole list
  when it ends in a Folder, and never inside one. While the tabs fit it follows the last of them;
  when they overflow it stays at the list's bottom edge and the tabs scroll above it. A thin rule
  sits above it, left out when no tab stands above, and `+ New tab` is centred in it with no favicon
  slot, in the sidebar's muted text, so it can't be taken for a tab. With the sidebar's key labels
  showing, `Primary+T`'s stands over its plus. A click does what `Primary+T` does. A middle or right
  click and a link dropped on it do nothing.
- While a new tab's Omnibar or Start page is open and nothing is committed, the "+ New tab" row is
  drawn as the tab on show is, with its wash and bar, and that tab is drawn as any other. `Escape`
  or a commit gives the tab its look back. The row stands in the reader's Spaces and in a Private
  window. In a Space at rest it is the list's only row, drawn on show while the Start page waits. An
  Agent Space has none, and its tab keeps its look. A Tab window has no sidebar, so no row; the main
  window's list keeps the row after the tabs Tab windows show.
- "New tab button in the sidebar", a switch in Settings' interface section under "Sidebar side", is
  on by default. It is `"sidebar-new-tab"` in `settings.json`, and Sync carries it. A change from
  Sync or the file applies without a restart. Off, the row is gone, and the tab on show keeps its
  mark while a new tab waits.
- While there are results, a hint row under the Omnibar's field, over a rule, names the keys that
  work the list, as the website's dash does, with `?` and "shortcuts" at its right end: `↑↓` as key
  caps and "select", `↵` and "go", in 11 px dim text over a rule. Command scope says "run" for `↵`
  and adds `⌫` and "back", which leaves the scope. The field answers the keys the key map names for
  the Omnibar, and the row names the same keys, so a key the row shows is a key the field answers.
  The words are translated. With no results there is no row. An item can join it beside `?`.
- The Omnibar ranks the typed text against the open tabs, Spaces, the active Space's local history,
  search keywords, and browser commands in one list. The tab on show is never a row, and a Private
  window lists no Spaces and no history.
- The Omnibar searches every Space's open tabs. The active Space's tab rows come before any other
  Space's, however weakly they hold the typed text, and the other Spaces' follow in Space order. A
  tab row from another Space names its Space as its label at the right edge, in the text colour,
  beside a small square. The square is in the Space colour, or for an Agent Space in the Agent
  accent while an Agent is attached and muted otherwise. Colour carries no text there, so it needs
  only 3:1. With Space colour off, the name and the square are muted, and the name turns to the text
  colour on the selected row. Committing it switches to that Space with the tab on show as one
  action: a tab the Space no longer holds leaves the reader where they were. The rows are read from
  what the session keeps of each Space, so listing them resumes, loads or thaws no page. A Private
  window lists only its own tabs.
- Engine suggestions, an installation-wide setting in Settings' network section, are off by default
  and stay out of Sync. With them on, the Omnibar asks a search engine for Engine suggestions only
  when Return on the current text would search: never for an address such as `github.com/foo` or
  `localhost:8080`, in command scope, for empty terms, or in a Private window. It asks the engine in
  the keyword chip, or the default engine, and only one with a suggest URL. It waits about 150 ms
  after the last keystroke, drops an answer for text that is no longer current, and gives up after
  about a second. A failed or slow answer lists nothing and reports nothing. The request goes
  through the browser's own network client with no cookies, no Space and the `Omaweb` user agent,
  and only an OpenSearch suggestions answer (`["typed", ["s1", "s2"]]`) is read.
- At most four Engine suggestion rows list below every local row, and one equal to the typed terms
  is dropped. A row shows the proposing engine's site tile, drawn as a keyword row's is, then the
  suggestion with the typed prefix in regular weight and the rest in bold, and `search →` at its
  right edge. Its screen-reader name is "Search <engine> for <suggestion>". Choosing it searches
  that engine for the suggestion, which is never opened as an address even when it looks like one.
  The Settings switch's note names the default engine, or says that engine doesn't offer
  suggestions.
- Each Omnibar row leads with a picture of what it names. A tab row draws the site's tile as the
  sidebar does, following the Use favicons and tint settings, so with favicons off it is the host
  code in the site's tint. A history row draws the same tile for its page and a keyword row for its
  engine's site. They take the favicon of an open tab on the same site in the same window, and
  otherwise the one the Space stored for the page or its site, as a restored tab does, with the host
  code and tint for a site the Space never loaded. They never show another Space's or window's
  artwork. Another Space's tab row draws the favicon that Space stored for its page, as the Space's
  outline does once it is on show. A Space row shows the Space's colour, and a command row its
  group's symbol, in the accent: full on the selected row and softer on the others. Omaweb never
  fetches an icon from the network to fill a row.
- A tab or history row reads as the title, then the host in the muted colour; a history row gives
  its full address to a screen reader as the row's description. At its right edge a row says what
  committing it does in a muted word at the row's own size, then an arrow in a key cap:
  `Switch to Tab`, `Switch to Space`, `Open`, `Reopen`, or a keyword followed by `Search`, in title
  case in English and as plain sentences in Finnish. A tab of another Space has that Space's name
  there instead, which is said once and not again beside the host. On the selected row the word
  turns to the text colour and the cap fills with the accent, its arrow in the panel's ground
  colour. The selected row is the website's: the accent at 14% over the panel, so the glass shows
  through it, with a 2 px accent bar at its left edge. The action is bright on the selected row and
  muted on the others. A command row shows its keys there instead, as key caps: one to a key, the
  bare binding before the chord, a quiet gap between bindings and no dot, right-aligned so the caps
  line up down the list, and the title elides before the caps clip. A keyword stays typed text.
  Every row's accessible name still says what it does.
- `Return` commits the typed address or search, even when a row matches elsewhere in its title. When
  an open tab's title or host starts with the typed text, that tab's row is selected instead and
  `Return` switches to it, and to another Space's tab only when no tab of the active Space holds the
  typed text. A field still holding the preset address commits it as typed.
- `Primary+K` and `:` open the Omnibar in command scope, shown as a leading `:` in the field: every
  action Omaweb can perform is fuzzy-searchable there, and each result shows the keys that invoke
  it, so the Omnibar is also how the keymap is learned. Its rows look like the rest of the
  Omnibar's: the group's symbol, then the title, with no group name. Typing `:` into the field
  narrows it to commands, and backspacing the `:` widens it to every row for the same text, so text
  that starts with `:` is never searched as typed. An action that cannot be reached from the Omnibar
  is a defect.
- Target-specific page actions are the exception to the Omnibar rule. An Omaweb-owned page context
  menu opens by pointer or `Shift+F10`; the Omnibar exposes Open page context menu, while actions
  such as copy link, save image, and Inspect element remain inside the menu because they require its
  target.
- Tabs reorder by pointer and keyboard. Pinned tabs stay within the Pinned section and ordinary tabs
  within the ordinary section. Duplicate tab opens the current address in a new ordinary tab without
  copying navigation history, form state, or a live page. The ordinary-tab context menu can close
  the other ordinary tabs or the ordinary tabs below it and never includes Pinned tabs.
- Themes reload at runtime from versioned JSON. A theme defines type as well as colour: font
  families, sizes and label spacing, and the tinting of tab tiles. Semantic opacity values control
  transparent surfaces, which fall back to an opaque color where accessibility settings require it.
  Blurring the desktop behind them is the window system's and is not required for them to read. A
  Transparent surface carries a still dither of one output level, added after its own opacity, so a
  blurred wallpaper's gradient seen through it does not band. The dither averages to the theme's
  colour, and an opaque surface or the empty window background has none.
- The sidebar's opacity is the theme's until the reader sets it. Settings' interface section has a
  Sidebar opacity slider from 50% to 100% in steps of 5%, with a reset that returns to the theme's
  value, and it can be moved with the arrow keys. It is the reader's override of the theme's
  `opacity.sidebar`, as the interface font size is of the theme's font: it stands until reset, and a
  theme switch changes the sidebar only while no override stands. The sidebar follows the slider as
  it moves, in an ordinary and a Private window. The value is kept as `sidebar-opacity` in
  `settings.json`, is local to the machine and is not synced. It does not change the sheet, overlay
  or window opacities, which stay the theme's, and the page viewport stays opaque.
- Quiet text is content, not decoration: a tab's title, the footer's controls. Whatever a theme
  names for it, Omaweb derives it from the theme's text, blended 65% over the opaque sidebar it
  rests on (the Private sidebar in a Private window), and holds it to WCAG AA against the grounds it
  rests on, the window, sidebar, surface, overlay and sheet and their Private counterparts, and
  therefore clear of the disabled rendering of ordinary text. A hover fill is not one of them. A
  page that follows the theme keeps the quiet colour the theme named. Chrome icon buttons are not
  quiet text: they rest in the theme's text colour. The address trigger's Site information button is
  the exception: it is as quiet as the host beside it, and a certificate error draws it in the
  urgent colour. A reader must never have to guess whether something is merely quiet or actually
  unavailable. Borders clear the WCAG AA non-text threshold against every surface they separate.
  Contrast repair keeps a colour's theme-supplied hue. Where a palette's own surfaces put a
  threshold out of reach, the colour that reads best on the worst of them is used and the rest of
  the theme is kept: the browser always follows the desktop's colours.
- The Agent accent keeps its theme-supplied hue and clears 4.5:1 against the window and the sidebar,
  since the page frame's label is written on it. It is kept apart from the accent.
- Private windows must remain visually distinct. Reduced-motion, increased-contrast, and
  reduced-transparency system settings override themes.
- A page that asks follows the theme. A document carrying `<meta name="omaweb-palette">` in its head
  is given the window's palette as `--omaweb-bg`, `--omaweb-sidebar`, `--omaweb-fg`,
  `--omaweb-accent`, `--omaweb-urgent` and `--omaweb-muted` on its root element, before it paints
  and again when the theme changes, and at no specificity, so the page's own definitions win. A page
  that does not ask is given nothing: which theme a reader runs is a fact about them, and a page
  learns it only by asking where the reader can see the asking. The website asks.
- A page is painted on the canvas every browser gives it: white, or the dark canvas the engine draws
  under a page that declares `color-scheme: dark`. A page that sets no background of its own is
  white under a dark theme, as its author saw it, unless Page darkening is on and the engine can
  darken: then it is drawn on the darkening ground, the dark theme's background or `#181a1b`, for
  every site the reader has not turned it off for, and the cover that stands in for it is dark too.
  The theme's colour is shown only where no page has painted yet, from the moment a document is
  created until its first paint, so a navigation under a dark theme never flashes a bright rectangle
  through the chrome, and the page on show keeps its canvas while the next document is fetched.

## Daily browser operations

- A two-finger horizontal touchpad swipe over a page runs what Gestures in Settings chooses for it,
  Back and forward unless the reader chose otherwise. Back and forward goes Back for a positive
  scroll delta and Forward for a negative one, following the system's scroll direction, and only
  where the page has history that way. Switch tab and Switch Space go to the previous for a positive
  delta and the next for a negative one, whatever the page's history. Nothing leaves the swipe to
  the page. It commits once on release after the swipe distance, 120 logical pixels unless the
  reader sets another, or a flick faster than 1000 px/s towards that direction; otherwise it
  cancels. Whichever axis first moves 6 logical pixels owns the gesture until release. An arrow
  follows the gesture without taking input or focus. Vertical scrolling, unphased wheel input,
  modified scrolling and synthetic glide never navigate. A content scroll chain that can consume
  that direction keeps the gesture, as does a horizontal overscroll containment policy. Frames,
  canvas, native input fields, fullscreen pages and opaque custom elements keep their gestures. An
  unanswered boundary query falls back to scrolling after 150 ms. A page hidden, replaced or
  destroyed during a gesture cancels it, and a stale query cannot navigate another page.
- A three-finger sideways touchpad swipe anywhere in the window, the page included, runs what
  Gestures in Settings chooses for it, Switch tab unless the reader chose otherwise. Fingers going
  left go to the next tab or Space, and Forward; fingers going right to the previous, and Back.
  Switch tab wraps from the last tab to the first and back as `next-tab` does, and Switch Space
  wraps as `next-space` does. It commits on release after the swipe distance or a flick faster than
  1000 px/s, and whichever axis first moves 6 logical pixels owns it. Back and forward goes on the
  page on show, a Glance over the tab included. Set to Nothing, the swipe is left to whatever else
  takes it. The compositor reports where the fingers went, not a scroll, so the reader's scroll
  direction setting does not turn it round: with natural scrolling it runs the way two fingers over
  the sidebar do, and with traditional scrolling the other way. It acts in the main window; a Tab
  window and a pop-up window leave it alone.
- Gestures in Settings, after Keyboard, has a card for each swipe: two fingers over the page, two
  fingers over the sidebar, and three fingers anywhere. Each card draws a touchpad and a hand in the
  theme's accent, with the number of fingers the swipe takes and an arrow for its direction, then
  names the swipe, says where the fingers go and offers Back and forward, Switch Space, Switch tab
  or Nothing. The cards stand two to a row, level, with their pickers in line. The card whose picker
  has the keyboard's focus draws its border in the accent, and while it has the focus or the pointer
  over it the hand slides across the touchpad and back; under reduced motion the hand stays still.
  One Swipe distance slider, from 60 to 240 px in steps of 10 and 120 by default, sets how far every
  swipe goes before it acts. A note says that Hyprland's own three-finger workspace gesture acts on
  the same swipe while it is on, so Three fingers should be Nothing then. The choices are `gestures`
  in `settings.json`, which holds only what the reader changed; an edit of the file applies at once,
  and Sync carries it. A Tab window or a pop-up window runs Back and forward from a swipe over its
  page, and with any other action chosen leaves the swipe to the page, since it has no tab or Space
  of its own to switch; a swipe over a Glance goes back and forward in the Glance.
- A touchpad scroll in a page glides on after the fingers lift and slows to a stop, as in GTK 4. The
  glide starts at the speed the fingers had over the last 150 ms before they lifted, so fingers that
  come to rest first leave the page where it is, and it slows as GTK's does. It scrolls whatever the
  fingers were scrolling, a nested scroller included. Fingers coming down on the touchpad, a scroll
  or a wheel, a click, a key, the window losing focus, a tab or Space switch and a page load each
  stop it. A mouse wheel scrolls exactly as far as each notch, with no easing.
- Every list and pane in the chrome glides the same way, with the same curve and the same stops:
  Settings, the sidebar's tab list, History, Agent activity, the Omnibar's results, the theme menu
  and the shortcut sheet. Its glide also stops at the list's end, as a page's stops at the page's
  end.
- Find belongs to one tab. Hiding the find interface retains its query and current match for that
  tab; navigation clears the matches and keeps the query ready to run again.
- Zoom belongs to one tab and supports increase, decrease, and reset. It enlarges the page over the
  Page scale: 100% is the page at the Page scale, and reset returns there. The engine draws a page
  between 25% and 500%, so zoom stops at the last step whose product with the Page scale fits, and a
  tab whose zoom no longer fits after the scale changes is drawn at the limit and keeps its zoom.
  The zoom notice names the tab's zoom ("Zoom 110%"), and `omaweb tabs` reports a tab's zoom and the
  Page scale as separate values. Normal reload respects cache, apart from the first reload after a
  Content blocking rule change. Reload bypassing cache does not, and Stop loading ends the current
  load without clearing page state.
- Browser fullscreen and site-requested fullscreen are separate. Site-requested fullscreen begins
  with a visible origin notice and always exits with `Escape`.
- Printing uses the native print dialog and includes the operating system's PDF destination. Where
  an engine provides a sandboxed PDF viewer, Omaweb opens PDFs inline with search, zoom, print, and
  download; another engine downloads the document and reports the missing capability.
- Screenshot page saves the page area as the engine drew it, at the display's device pixel ratio and
  with none of Omaweb's chrome, as a PNG named for the page's title and the moment into the
  downloads location, and lists it in the downloads list as a finished download. Copy screenshot
  puts the same image on the clipboard. Screenshot full page and Copy full-page screenshot take the
  whole document from top to bottom instead, a screenful at a time, with what the page fixes to the
  viewport drawn once at the top and what it makes sticky drawn once where it sits in the page; the
  reader's scroll position, selection, and fixed and sticky elements are as they were afterwards. A
  page taller than 32,767 device pixels is refused, naming that limit, and leaves no file behind. In
  a split the active tab is captured; a Space at rest and the Start page have no page to capture and
  say so. A Private window's screenshot lands in the same downloads location, because the reader
  asked for a file.
- Open file uses the native file picker for an explicitly selected HTML, text, image, or PDF file.
  Local pages receive no broad filesystem access; applications that need several local resources use
  a local server.
- File selection and Save link as use native dialogs. Omaweb owns tab-modal JavaScript and
  HTTP-authentication prompts. Repeated JavaScript prompts can be stopped for the page, and HTTP
  credentials last only for the engine session.
- External-protocol requests name the application, scheme, origin, and full destination before
  leaving Omaweb. An allow decision may be remembered for one origin and scheme within one Space;
  Private windows never remember it.
- Audio indicators and mute controls remain visible for audible tabs. Muted autoplay is allowed,
  while audible autoplay waits for interaction with the origin. A retained Pinned tab may continue
  playback while its Space is inactive.
- The Sounding tab is announced to the desktop as one media player for the browser. It carries what
  the page declares about what is playing, falling back to the tab's title, and answers the play,
  pause, next, previous, and stop the desktop sends by invoking the page's own handlers. A paused
  page keeps the player and yields it to a tab that is still playing; a page that stops playing
  withdraws it. A Private window announces playback and the controls, and nothing that says what is
  playing.
- Picture-in-picture is unavailable on the Qt engine. A video's controls offer no picture-in-picture
  button, `document.pictureInPictureEnabled` is false, and a page's `requestPictureInPicture()` is
  rejected with a `NotSupportedError` the page can catch. The floating window waits for an engine
  that surfaces the request.
- Form history remembers what the reader typed into an ordinary text field when its form is
  submitted, under the field's name or else its id, within the Space of the page. Only a value the
  reader typed or picked from the list counts, never one the page wrote or sent prefilled, and an
  Agent tab's forms are not kept. The field is a text, search, email, telephone or URL input in the
  page's main frame. It never remembers a password field, a field or form the page marks
  `autocomplete=off`, a field marked as a card, password or one-time code, a field whose name reads
  as a card number or security code, or a value of thirteen to nineteen digits that passes the Luhn
  check, whatever the field is called. Submitting a value again makes it the most recently used. A
  Private window neither offers nor remembers anything, and form history stays out of Sync.
- Focusing a field with history opens a suggestion list Omaweb draws on the component kit's popup
  surface, at least as wide as the field, under it, or above it when the page has no room below, and
  none while the field is scrolled out of the page. It lists the field's values most recently used
  first, at most six, each with the typed prefix in regular weight and the rest in bold, and leaves
  out a value equal to what the field holds. Typing narrows it to the values that start with what
  was typed. The field keeps the keyboard: the page gives up `Down`, `Up` and `Escape` only while
  the list is shown, and `Enter` and `Shift+Delete` only while the keyboard has highlighted a row; a
  pointer over a row only shows it. `Enter` or a press on a row fills the field and closes the list,
  `Shift+Delete` forgets the highlighted value, and `Escape` closes the list until the field is
  focused again; a Glance closes on the next `Escape`. No value reaches the page until the reader
  accepts it.
- Settings keeps the reader's addresses, each a name, street, postal code, city, country, phone and
  email, and lists, adds, edits and removes them. An address needs a name. Addresses belong to the
  browser rather than a Space, are offered in every Space and never in a Private window, and stay
  out of Sync.
- A text field or text area whose autocomplete token is `name`, `given-name`, `family-name`,
  `street-address`, `address-line1`, `postal-code`, `address-level2`, `country-name`, `tel` or
  `email`, after any section, `shipping`, `billing` or contact word, offers the saved addresses in
  the suggestion list whether or not form history keeps the field, once the reader has pressed the
  field or typed into it. A field the page focused itself offers none until then. The addresses come
  first, each its name with the street and city muted under it, then the field's form history below
  a divider, six rows in all. Typing narrows them to those whose value for the field starts with
  what was typed.
- Accepting an address fills the focused field and every empty field with one of those tokens in its
  form, or outside any form when the field has none. A field that already holds a value keeps it.
  The fill is only for the focus the list was drawn for: a page that moved the keyboard since gets
  nothing. A `given-name` takes the name but its last word, a `family-name` its last word, and a
  select marked `country` or `country-name` the option whose value or text matches the country; a
  text field marked `country` asks for a code an address does not hold and is left alone. It fills
  only a field the reader could type into and see: one that is drawn, not transparent, at least four
  pixels each way and not before the page's start. A field clipped away or covered by another
  element is not caught. It leaves a field the address has no value for as it was, and form history
  does not keep what it filled. `Shift+Delete` forgets no address; Settings removes one.
- Payment cards are kept in the desktop's Secret Service, one item each, whose attributes hold only
  Omaweb's schema name and a random identifier and whose label is the same for every card, and
  nowhere else: not in Omaweb's data directory, not in Sync, not the last four digits. The keyring
  is read the first time a card is needed, so a locked keyring asks to be unlocked then; one the
  reader left locked is asked again only from Settings, never by a page or a field. A machine with
  no Secret Service has no payment cards, and Settings says the desktop offers no secret store.
  Cards belong to the reader rather than a Space, are offered in every Space, and a Private window
  neither offers nor saves one.
- Settings lists, adds, edits and removes cards, each by its nickname, or its brand, and its last
  four digits, with the name on the card and the expiry under them. Once saved, a card's number is
  shown only as its last four digits, and an edit that leaves it empty keeps it. A card needs 12 to
  19 digits that pass the Luhn check. The security code is never stored.
- A text field whose autocomplete token is `cc-number`, `cc-name`, `cc-given-name`,
  `cc-family-name`, `cc-exp`, `cc-exp-month` or `cc-exp-year`, after any section, `shipping` or
  `billing` word, offers the saved cards in the suggestion list while it is empty, once the reader
  has pressed it or typed into it, in the main frame or any frame below it. A page whose certificate
  the engine did not accept without an exception, a waived check included, and a plain HTTP page are
  offered none, and the list says the cards are offered only on secure pages. What is typed into a
  card field is never reported to the shell.
- Picking a card is the confirmation: there is no second dialog, and nothing is filled without it.
  It fills the focused field and every empty card field of its form, in that field's frame and no
  other: never the page around a payment frame or a frame beside it. The number, the name split as
  an address's is, and the expiry as the field asks for it (MM/YY, MM/YYYY, a month or a year, a
  select by its option's value or text) are filled; the security code is left for the reader. Site
  information lists each fill for the rest of the page's life, by the card's last four digits and
  the origin of the frame it went into when that is not the page's own. Nothing about a fill is
  written to history or to disk.
- When the reader submits a form, in a secure context and in the tab on show, whose `cc-number`
  field still holds what they typed, a bar on the permission bar's surface offers "Save card ••••
  4242 to the keyring?", naming the site and the Space, with Save and Not now. A value the page
  wrote, a field the page had put text in when the reader started typing, a submit the page made up,
  and one with no input of the reader's behind it, as `requestSubmit()` makes one, offer nothing.
  The card is taken from the page by a call of the shell's own, never over the page's console, and
  held in memory until the offer is answered or another tab is on show. Not now forgets it, and
  nothing is remembered per site. No offer is made in a Private window, without a Secret Service, or
  for a card already saved. The security code is never read.
- While an Agent's step runs in a tab, or the tab is an Agent's, what its page reports typed is not
  the reader's: form history keeps none of it, no address or card list is offered, and no card is
  offered for saving. A step is held for a second after it answers, since a submit it made is heard
  after, and its page forgets which fields were typed into.
- Clear browsing data offers Payment cards as a category of its own, off each time the dialog opens,
  which deletes every saved card from the keyring whatever the time range.
- Video decodes on the GPU where the host has a working VA-API driver, and in software where it has
  none. A missing driver is not a refusal to start, and the driver packages are `optdepends` rather
  than dependencies because which one a host needs depends on its GPU.
- Omaweb supplies no spellchecker, translation, Reader mode, View source command, print preview, or
  installed-web-application model. The desktop print dialog owns preview and PDF output.

## Browser-owned pages

- History is a browser-owned full-page sheet using no web engine. Over a live page it blurs that
  page; in a Space at rest it uses the native window backdrop. It searches only the active Space and
  deletes one visit, one origin, a time range, or the entire Space history. Deleting history also
  deletes the stored favicons of the pages it names, except one a tab in that Space's sidebar still
  shows and one whose page is still in History. Private windows record none.
- Settings clears selected cookies, storage, cache, permissions, history, and form history for one
  Space and time range by default. Clearing every Space is a separate explicit choice. Deleting a
  Space removes all of its browser-managed data after confirmation.
- A configurable local search-engine list stores a name, query URL, optional suggest URL, and
  optional keyword. Omaweb ships DuckDuckGo (`d`), Google (`g`), Bing (`b`), Brave Search (`br`),
  Kagi (`k`), Ecosia (`e`) and Startpage (`sp`) configured, with DuckDuckGo as the default. A list
  saved before they shipped is given the ones it lacks once, and an engine deleted afterwards stays
  deleted. Each ships with a suggest URL that answers in OpenSearch suggestions JSON, except Kagi,
  whose endpoint needs a subscriber's session token. A list saved before suggest URLs existed gives
  a shipped engine its suggest URL once, and only while its query URL is still the shipped one. The
  add-engine form takes a suggest URL with `{query}` between the query URL and the keyword. Left
  empty, the engine offers no Engine suggestions.
- A keyword is matched case-insensitively and stored lowercased, so two keywords that differ only in
  case cannot both be saved. The Omnibar names the engine a typed keyword selects while it is typed:
  the space after the keyword moves the engine into a chip ahead of the terms, Backspace on empty
  terms puts the keyword back as text, and the field describes itself to a screen reader as "Search
  <engine> for <terms>", or the default engine for text with no keyword. No row repeats it. The
  keyword alone opens the engine's front page. While the text could still become a keyword, the
  Omnibar offers each matching engine other than the default as a row beneath the history rows.
- Bare public hosts try HTTPS first and offer an explicit insecure-HTTP retry after failure. Bare
  localhost addresses, IP literals, explicit ports, and reserved `.test` and `.localhost` names
  resolve as local addresses rather than searches. Explicit schemes remain unchanged.

## Developer tools

- Open developer tools attaches the current engine's inspector to one tab. The Qt adapter docks the
  bundled Chromium DevTools frontend on the right of the tab through `WebEngineView.devToolsView`; a
  draggable width survives restart. An engine without an inspector reports the command unavailable.
- One Developer-tools view may inspect a tab. It survives navigation and Space switches without
  changing tabs, hides while another tab is visible, and returns with the inspected tab. Closing the
  tab, moving it to another Space, or closing Developer tools detaches it. Developer tools never
  restore after restart.
- Inspect element in the page context menu opens Developer tools and selects its target, and
  `Primary+Alt+C` does the same from the keyboard. Private tabs may be inspected, and their
  Developer-tools storage expires with the Private session.
- Developer tools are drawn in the active theme: the interface, its type, and the colours source,
  markup, and stylesheets are read in. Markup structure, its brackets, separators and quotes, is
  drawn quieter than the names between it, as an editor draws them. The theme names the syntax
  colours; the rest of the inspector follows the same palette. An inspector Omaweb cannot colour is
  left in the engine's own palette rather than approximated.
- Remote debugging is available only through the explicit `--remote-debugging[=port]` launch option,
  bound to loopback. Omaweb prints its address and a warning, never enables it during an ordinary
  release session, and disables Private windows for that launch.

## Page context menu

- Right-clicking a page opens an Omaweb-drawn menu in the active theme. The engine reports what was
  under the pointer as plain values, a position, the addresses under it, the selection and whether
  the target takes typing, and draws no menu of its own.
- The menu offers what Omaweb can do with what was pointed at: a link opens in a new or background
  tab, its address copies, and Save link as saves it; an image or media address opens, copies and
  saves, and an image also copies as a picture with Copy image; a selection copies. Navigation, the
  page address, and Inspect element are always listed.
- A selection also offers `Search for "<selection>"`, which opens a new tab at the end of the
  Space's tabs, as Open link in new tab does, with the default search engine, whatever the selection
  reads as, so a selected domain is searched for rather than opened. The label collapses whitespace
  and elides at about 32 characters. The menu widens to fit that label, measured in the type the
  rows are set in, so all of it shows, closing quote included, at the reader's text size and inside
  the window. A menu without the row keeps its width. A Private window searches in that window.
- A link also offers Open link in Space and Open link in Private window, which send it where a Link
  rule would: a link clicked in a page is never rerouted, so the reader chooses. Open link in Space
  lists the reader's own Spaces except the one on show, in the footer's order, each with its Space
  colour. A link sent to a Space arrives as a routed link does: a new tab in that Space, a switch to
  it, and the Space notice. Open link in Private window opens as a Link rule's `"private"` target
  does, in the Private window shown most recently or a new one. Open link in Space is unavailable
  with one Space and in a Private window, and both rows are unavailable in an Agent Space. The rows
  have no keys, because the menu keeps its target.
- A command that cannot run here is listed and unavailable rather than hidden, and the keyboard
  passes over it. Arrow keys move, `Return` runs, `Escape` closes and hands the keyboard back to the
  page.
- The menu does not offer Save page or View page source. Developer tools already show a page's
  source, and a file worth keeping is a download.

## Keyboard navigation

Keyboard navigation is a built-in setting, not a Web extension. Native commands control browser
chrome. An engine adapter injects a small page script for scrolling, link hints, and page commands.

Every binding lives in one versioned JSON file, so rebinding, sharing, or backing up a keymap is
editing or copying that file. It holds two maps: `bindings` for page commands the injected script
performs, and `browser` for commands Omaweb performs itself. Chords stay live at all times;
single-key browser commands follow the Keyboard navigation setting, because only they can be
confused with typing on a page. Editable controls receive typing regardless, and `Escape` leaves a
focused field so the bindings come back, except where the site has asked to keep the key.

The feature has no persistent Normal or Insert state. Sites may bypass selected conflicting keys or
all page-level keys.

The default browser commands include:

- `H` and `L` for history, `r` to reload, `o` to open an address.
- `J` and `K` to move between tabs, `1`–`9` to jump to one, `x` to close, `X` to reopen, `t` for a
  new tab, `p` to pin.
- `Primary+O` and `Primary+I` to jump back and forward through the Tab jump list. Opening a file has
  no default key and stays in the command scope.
- `Primary+1`–`Primary+9` for a specific Space.
- `Primary+B` to hide the sidebar, `Primary+E` to focus it, `Primary+,` for settings, and
  `Primary+K` or `:` for the Omnibar's command scope.
- `Alt+H`, `Alt+J`, `Alt+K` and `Alt+L` to move the keyboard between the regions on screen.
- `Primary+Shift+I` for Developer tools, `Primary+Alt+C` to inspect an element, `Primary+Shift+C` to
  copy the address of the page on show, `Primary+Shift+L` for Site information, and
  `Primary+Shift+S` for the Site style panel.
- `Primary+F` or `/` to find in the page, `Primary+G` or `n` for the next match and
  `Primary+Shift+G` or `N` for the previous one.
- `Primary+=`, `Primary+-` and `Primary+0` to zoom the tab in, out and back to 100 percent.
- `Primary+Shift+R` or `R` to reload bypassing cache, `Primary+.` to stop loading, `Primary+P` to
  print, and `Primary+Shift+F` for fullscreen.

The default page commands include:

- `f` labels click targets and activates the selected target in the current tab.
- `Shift+F` labels the same targets and opens the selected target in a background tab.
- Vim-style scrolling commands such as `j`, `k`, `gg`, and `G` when the site does not own those
  keys. Presses add to one glide rather than queueing separate animations, so a held key is one
  continuous run. A jump to either end covers the same last stretch whatever the page's length. A
  scroll from anywhere else, a wheel or the page itself, ends the glide where it landed, and
  `prefers-reduced-motion` moves the page in one step.

## Privacy and security

- No telemetry, advertising identifier, browser account, hosted Omaweb service, Google push service,
  or automatic crash upload.
- Sync is an optional Linux Feature module. Its forge login is an identity, not an Omaweb Account,
  and a daily-driver build remains local-only until the reader connects it.
- A machine that connects Sync to a repository already holding Spaces takes the repository's Spaces
  and their tabs. Its own Spaces are replaced, whether or not they were used, and the repository's
  first Space becomes active.
- Every automatic network request is documented.
- Every build refuses to start when its command line or `QTWEBENGINE_CHROMIUM_FLAGS` disables the
  renderer sandbox. On Linux, a failed sandbox prerequisite stops startup with a diagnostic that
  identifies the setting and required value. Omaweb reports renderer isolation only after verifying
  it. It does not describe QtWebEngine's in-process network service as sandboxed. Flags Omaweb adds
  to the engine command line itself are audited by the same rule as flags from its command line and
  from `QTWEBENGINE_CHROMIUM_FLAGS`.
- The Ladybird variant is experimental and unsuitable for sensitive browsing while Ladybird remains
  in alpha. Ladybird's first public alpha, tag `2026.47.7`, warns to expect crashes and not to rely
  on its security.
- Site permissions belong to an origin within one Space and support allow once, persistent allow,
  and block.
- Camera, microphone, geolocation, notifications, and clipboard read use the three Site-permission
  decisions. Screen sharing requires approval each time. USB, Bluetooth, serial, and MIDI remain
  outside the first daily-driver contract.
- Native notifications name both origin and Space; activating one switches to its tab. Only a Pinned
  tab with Keep active enabled can generate a notification while its Space is inactive. A Private
  window raises none: a desktop notification records the origin in a list that outlives the private
  session and is read by whoever is at the machine.
- A site that asks for a security key or a passkey is answered through Omaweb's own prompt, a bar in
  the place the Site-permission question takes, naming the site the key would sign in to and the
  Space, or the Private window. The engine moves one request through its steps and the prompt
  changes in place: touch the key, enter or choose its PIN with the attempts left where the engine
  reports them, choose one of the accounts the key holds, or a failure that names its cause in one
  line. `Escape`, Cancel and Close decline in every step, which the site sees as the reader
  declining, and so does leaving the tab or closing the page. Only the page in front of the reader
  may ask; any other is declined without a prompt. An Auxiliary window asks in the window that
  opened it.
- Security keys reach the Qt engine over USB HID only. The Arch package's QtWebEngine is built
  without Bluetooth, so a phone cannot answer over hybrid transport, and Chromium has no platform
  authenticator on Linux, so a passkey stored on the computer cannot either. The touch prompt and
  every failure say which of these the engine cannot reach. QtWebEngine raises a request only once
  it has something to ask, so a key that needs no PIN and holds one account for the site is touched
  without a prompt, and a request no key answers shows nothing until it times out. The engine names
  an account only by the name the site stored on the key, so that is what the account chooser shows.
  A site that asks what the browser can reach before offering a passkey, with
  `PublicKeyCredential.getClientCapabilities()`, is told the same: no hybrid transport and no
  platform authenticator. The engine reports conditional mediation available, as Chromium on Linux
  does.
- Third-party cookies are blocked by default. Authentication and payment flows may receive a
  temporary origin-specific allowance listed in Site information's third-party detail and revocable
  from it.
- Global Privacy Control is on by default and browser-wide. While it is on, every request from every
  Engine profile carries `Sec-GPC: 1`, subresources and the engine's own requests on a page's behalf
  included, and `navigator.globalPrivacyControl` reads `true` in every frame. Spaces and Private
  windows send it alike. The privacy section of Settings shows the setting and turns it off, which
  turns off both the header and the property, and the choice survives a restart. Omaweb sends no Do
  Not Track header and offers no per-site exception.
- Every Engine profile, in a Space, a Private window or an Agent Space, sends the engine's default
  user agent without its `QtWebEngine/<version>` token and the space before it, on every site. Sites
  such as WhatsApp Web answer that token with an "update your browser" page. The rest of the string
  is the engine's own, so an engine update reports its own Chrome version, and `navigator.userAgent`
  matches the header. Client hints stay as the engine sets them. There is no per-site override and
  no setting.
- Every page and frame has Chrome's `window.chrome.app`, `chrome.csi` and `chrome.loadTimes`, whose
  functions read as native code and answer as Chrome does for a page that is not an installed app.
  Google's sign-in refuses a browser without `chrome.app` (#711, #766). The engine defines them, and
  Omaweb adds no script of its own and offers no user-agent tricks.
- Every Engine profile, in a Space, a Private window or an Agent Space, sends one language in
  `Accept-Language`: the first of the locale that chooses the interface language, with its region
  (`fi-FI` for `fi_FI`, `en-GB` for `en_GB`), the language alone where the locale has no region, and
  `en-US` for the `C` and `POSIX` locales. The header has no further languages and no q-values, and
  `navigator.languages` holds the same one. A locale change takes effect on the next launch. There
  is no setting.
- HTTPS-only mode is on by default and browser-wide. Every top-level `http:` navigation, typed,
  followed from a link, redirected to or opened from another application, is sent as `https:` before
  it leaves the browser; subresources stay with the engine's mixed-content policy, and the addresses
  the Omnibar sends over plain HTTP, a Local-development site's and a name without a dot given a
  port, are left alone. Where the upgraded address cannot be loaded, where the site sends the load
  back to plain HTTP, or where a form would be sent to a plain address, Omaweb draws its own page
  over the engine's error naming the host and why, and offers going back, loading the plain address
  once, or using plain HTTP for that site in the Space for good. A Private window offers only the
  first two and remembers nothing. The remembered choice is kept with the site's permissions, so
  resetting them takes it back. A certificate the upgraded address cannot prove is the certificate
  interstitial's, as for any `https:` page. Site information says when a page arrived through an
  upgrade. The privacy section of Settings turns the mode off, and the choice survives a restart.
- Secure DNS is off by default and browser-wide. Off, names are looked up by the system's resolver.
  On, every name is looked up over DNS-over-HTTPS by the resolver the reader chose in the privacy
  section of Settings: Quad9, Cloudflare, Mullvad, or an `https:` address the reader types, which is
  refused before it is saved if it is anything else. It is secure mode only, so a resolver that
  cannot be reached fails the lookup rather than falling back to the system in the clear, and Site
  information names the resolver that could not find a page. A change applies at once, and the
  choice survives a restart. Spaces and Private windows follow it alike. Omaweb checks a typed
  address before saving it, and the engine checks it again; should the engine still refuse one,
  names go back to the system's resolver and Settings says so in the urgent colour rather than
  quietly.
- A page's WebRTC calls are offered the public interface only, on by default and browser-wide. Every
  Engine profile, a Space's and the Private windows' shared one, carries the engine's
  `WebRTCPublicInterfacesOnly` policy, so a page gathering candidates reads the address of the
  default route and not the reader's other interfaces, a VPN's hidden one included. A call still
  connects through that route or a TURN relay. The privacy section of Settings shows the setting and
  turns it off for a reader whose peer is on the same network, which reaches the open profiles
  without a restart, and the choice survives one. Site information does not report it: it is a
  browser policy, not a page's state. A build running on a Qt it was not compiled against cannot set
  the policy, leaves the engine's default of every interface, and says so in the setting's place.
  Omaweb offers no per-site exception and cannot disable WebRTC outright.
- The address trigger reports secure connection, insecure connection, or certificate error only from
  facts the adapter can prove.
- Site information is a card about 400 px wide that floats from the address over the page edge, on
  an opaque ground, with every corner on Omarchy's corner radius and 12 px inside every edge. A band
  in the verdict's colour leads it: a badge and "Connection is secure", "Not secure", the
  certificate error, or "Omaweb's own page" for the Start page, with a second line that qualifies it
  (encrypted, upgraded by HTTPS-only mode, waived for this session, readable on the way, nothing
  loaded, or the Secure DNS resolver that could not find the site). The badge centres on the verdict
  and its second line together. The site's host follows, then four tiles, each a value, a label and
  `›`: Certificate with its issuer (over TLS only), Blocked with the request count, Cookies and site
  data with the cookie count the engine holds for the site, and Third parties with the count
  allowed. Then a row for each permission the site asked for or the reader decided in this Space,
  with an Allow, Ask or Block dropdown that is stored for the Space at once and makes the engine
  forget its own record, and a site that never asked has none. Then where a link to the site from
  another app opens, "acme.com opens in" and a picker. Clear site data and Reset permissions close
  it, side by side, each confirmed in the centred dialog first.
- A tile opens its detail inside the card, which keeps its width and place, with "‹ <host>" to go
  back. Enter opens the tile the arrows are on, Escape steps back to the top, and Escape again
  closes the card. The address trigger's button opens it at its top, and the "Site information"
  command, `Primary+Shift+L` by default, at its top. A collapsed sidebar peeks while the card is
  open.
- The certificate detail shows the chain from the site's own certificate to the trust anchor, one
  selectable entry per certificate, with subject, issuer, validity period, SHA-256 fingerprint, and
  subject alternative names, each copyable. The certificate interstitial opens the same detail for
  the certificate it refused, so a reader can judge a Local-development site's certificate before
  letting it through, and Escape hands the keyboard back to the question. A Private window shows it
  like any other window. The chain a page arrived over comes from the engine patch that reports it
  ([ADR 0054](../adr/0054-read-a-pages-certificate-from-the-engine.md)); an engine without it shows
  only the chain a failure was raised for.
- Site information states facts about the site and never what this build's engine cannot do. The
  privacy section of Settings states each shortfall, and only on an engine that has it: that it
  cannot report a certificate failure, cannot show the certificate a page arrived over, cannot
  refuse a third party, keeps no site data on disk, or is not blocking insecure content.
- Certificate failures block by default. A Local-development site's main frame may receive a
  one-time exception only when the engine marks the failure overridable. Subresource, fatal,
  public-site, and remembered exceptions are refused, and the address trigger keeps the exception
  visible. Omaweb writes no exception down, so a later session asks again; an engine that holds an
  accepted certificate for the rest of its profile's life and offers no way back is why the trigger
  keeps reporting the error rather than trusting the engine to report it.
- Active mixed content remains blocked. Omaweb never enables an engine-wide insecure-content
  override.
- URL reputation is not part of the daily-driver contract. Omaweb documents that it does not provide
  phishing, malware, or download-reputation verdicts and does not present Content blocking as
  equivalent protection. A future provider integration must first resolve licensing, credentials,
  update format, privacy, false positives, bypass behavior, and offline operation.
- Site data is cleared at whichever scope the engine can reach, and the dialog names which that is.
  Site information's Clear site data empties one origin's storage, databases, caches and service
  workers from inside its own page. Cookies and cache go for a whole Space, from Settings' Browsing
  data only, and the cookies detail names their size as the Space's.
- Executables, scripts, installers, disk images, and common archives require confirmation before
  download. The prompt identifies the file type. Omaweb never opens a download, removes its execute
  permissions, and records its source address in operating-system metadata. Automatic downloads and
  a site's second concurrent download require a revocable Site permission.
- Ordinary downloads start in the configured directory. This directory is global reader
  configuration, not Space data. Every window uses it, and Private windows cannot change it. The
  downloads list shows progress and the actions available for each item. A reader can cancel an
  active download, retry an interrupted one, reveal a finished file, or remove its history record
  without deleting the file.
- The Download mark in the Status island shows the number and combined progress of active downloads.
  Activating the mark opens the island on progress by file, which leads on to the downloads section.
  Files without a declared length show an unknown size instead of a percentage. The mark uses the
  window's live downloads, so it works in Private windows. It remains in a finished state until the
  saved-file notice closes. Chromeless windows have notices but no sidebar footer or Status island.
- Save link as, and a download whose name is already taken, use the native save dialog.
- CI checks the approved QtWebEngine and Chromium security baseline weekly. Settings reads the same
  baseline file. A Qt patch with security fixes requires an Omaweb update within seven days.
  Settings marks builds below the baseline as unsupported previews.
- Public builds ship the engine's proprietary media codecs, H.264 and AAC among them, and an engine
  test holds that. Omaweb does not ship or download a DRM module (see Distribution).
- Omaweb offers no custom user agent, globally or per site. A changed user agent makes a reader
  easier to tell apart, and mostly works around sites that turn away browsers other than Chrome.

## Distribution

- The first daily-driver package is a native Arch package for Linux and Wayland. Linux
  default-browser integration registers HTTP and HTTPS handling and changes the default browser only
  through an explicit command.
- Release and update delivery belongs to the Linux package. Omaweb does not ship an
  application-level updater.
- macOS application bundles are development and test artifacts. Omaweb does not sign, notarize,
  publish, or qualify them for end-user distribution.
- Open-codec and proprietary-codec audio and video, camera, microphone, and screen sharing belong to
  the daily-driver contract.
- Omaweb does not ship or download Widevine or any other DRM module. The engine looks for a Widevine
  library already on the machine, such as one that Chrome, Chromium or Firefox fetched, and loads it
  without any action by Omaweb or the reader. Omaweb neither helps nor hinders that, promotes it
  nowhere outside these requirements and the README, and gives no support for a service that does or
  does not play. Playback through such a library has been seen
  ([research](../research/widevine.md)). Finding one unaided on aarch64 needs an engine patch and is
  not planned.
- Omaweb follows operating-system proxy settings and trust stores. It may report detected state and
  document launch-time development overrides, but it stores no proxy credentials and owns no
  certificate-authority database.

## Content blocking

Content blocking is built in and engine-neutral. EasyList and EasyPrivacy are subscribed and enabled
on a first run, and either can be disabled or removed. It supports subscribed lists, network and
plain CSS cosmetic rules, exceptions, common resource types, first-party and third-party matching,
domain restrictions, entity domains, automatic updates, per-site disabling, user lists, and a
blocked-request count in Site information.

The first run is recorded, so a list a user removes stays removed across restarts. When there are no
subscriptions, Settings says so and offers the two default lists back.

EasyList Cookie, the easylist.to list that hides consent banners, is a Known list: Settings names it
with its source and license, and one action subscribes it. A first run does not subscribe it, so a
site's consent choice stays the reader's unless the reader asked the browser to take it. Subscribed,
it is a subscription like EasyList, with the same updates, per-site disabling, and Refusal tally,
and a reader who removes it is offered it again rather than given it. Fanboy's Annoyances,
anti-adblock lists, and regional lists are not offered.

A list's `$popup` rules decide which windows a page gets to open, and a window they refuse counts as
a blocked request. A middle- or ctrl-clicked link, which opens a background tab, is the user asking
rather than the page, and is never refused.

Hiding rules written against a page's own hostname are in the document before the page's markup
renders, so a hidden element never appears first. Rules written against no particular site are
matched against the classes and ids the page actually carries rather than sent in full, and a site
with a `$generichide` exception is not matched against them at all. Each frame of a page is surveyed
for those names as soon as its DOM is parsed and watched afterwards: an element added later that
carries a class or id the survey did not see is hidden within a fraction of a second, whether a
script filled an ad slot or a detection page inserted its bait. The watch asks only about names the
frame has not been asked about before, the first of them at once and the rest at most once per short
interval, and a document that keeps producing new names stops being asked about after a fixed number
of surveys. A frame that was not surveyed is not watched, and a navigation starts the new document's
survey and count from nothing.

A `##+js(...)` rule names a function from the vendored uBlock Origin scriptlet library and supplies
its arguments; a list never supplies code. The named function runs in the page before the page's own
scripts, because a check it neutralises has otherwise already run. A site the user turned blocking
off for runs none. The scriptlets uBlock Origin gates behind trust are refused outright, as are
names the bundled library does not carry, and a rule naming either is reported as unsupported rather
than counted among the rules the list contributed.

A `$redirect=` rule names a substitute resource from the vendored uBlock Origin library, and Omaweb
serves that body in place of the request rather than refusing it outright, so a page waiting on a
tracker finishes loading instead of stalling. A `$redirect-rule=` serves its substitute only once a
separate rule has refused the request. A rule naming a body the bundled library does not carry is
reported as unsupported rather than counted among the rules the list contributed. A `$removeparam`
rule refuses nothing: the request goes out with the tracking parameters the rule names stripped off
the address the site receives.

The element whose request was refused, or answered with a substitute, is taken out of the layout: an
image, frame, object, embed, video, or audio element whose address Content blocking refused reads
`display: none`, in the main frame and in every subframe, so a reader sees no broken-image icon
where an ad was and a page measuring its own bait reads it as hidden. An element whose request
failed for any other reason is left as the engine draws it, the collapse does not move the Refusal
tally, and a refused script or stylesheet has no element to collapse.

On the Qt engine, a procedural cosmetic rule written against a site hides, restyles or removes what
it matches, in the main frame and in every subframe, and keeps doing so as the page changes
([ADR 0052](../adr/0052-apply-procedural-cosmetic-filters.md)). A rule change reaches an open page
in place, except that an element a `:remove()` rule deleted returns only when the page reloads. A
generic procedural rule, and one using an operator the pinned parser lacks, is reported in a
category of its own. A `$specifichide` exception takes a site's own cosmetic rules away, procedural
ones included, and an `$elemhide` exception its generic ones as well; scriptlets are not cosmetic
rules and still run.

Omaweb does not claim full uBlock Origin compatibility. Response rewriting, content security
policies, HTML filtering and dynamic rules are outside the first contract. A subscribed list keeps
the rules this contract does parse; Settings reports what each list contributed and what it skipped.

On the Qt engine Omaweb ships, a subresource request the lists let through is checked again under
each name in its host's CNAME chain, so a tracker served from a site's own subdomain is refused as
the tracker it is. With Secure DNS on the engine sees the whole chain; through the system resolver
it sees the chain's last name only. The engine resolves the host through the Space's own resolver,
and makes no lookup for a main-frame navigation, an IP literal, or a request behind a proxy. A name
on the request's own site is not checked. A `$cname` rule that turns this off for a host is reported
unsupported, because the pinned parser does not read it. An Omaweb built against another engine does
not uncloak, and Settings says so ([ADR 0050](../adr/0050-uncloak-cname-trackers-in-the-engine.md)).

Site information lists the requests Content blocking refused on the page beside the Refusal tally,
and names the name from the CNAME chain an uncloaked one matched.

A rule change applies to the requests a page makes after it: a list update, a user rule, or a site
whose blocking was switched on or off. The first reload of a tab after a rule change reads the page
from the network rather than the cache, so an image or script the page already held is asked for
again under the new rules, and the reload after that keeps the cache again. A page that asks again,
without a reload, for a resource it already holds is given the copy it holds, and the change reaches
that resource at the page's next load.

## Daily-driver non-goals

- Bookmarks
- Integrated terminal
- Web extensions other than a Known extension
- Browser Account system
- Password management by Omaweb itself
- Browser data import
- Installed web applications
- Additional ordinary browser windows or detached tabs
- Translation, Reader mode, or View source
- A custom user agent, globally or per site: it makes a reader easier to fingerprint and mostly
  works around sites that turn away browsers other than Chrome
- Print preview: the desktop print dialog owns preview and PDF output
- Shipping or downloading a DRM module such as Widevine. A library already on the machine is the
  reader's own, and the engine uses it as Distribution describes.
- Picture-in-picture on the Qt engine: QtWebEngine turns it off in every page and offers no way to
  draw a video outside its page ([research](../research/picture-in-picture.md))
- USB, Bluetooth, serial, or MIDI permissions
- macOS distribution
- AppImage or Flatpak packaging
