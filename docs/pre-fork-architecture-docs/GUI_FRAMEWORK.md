# GUI Framework (libwiigui, forked)

Defined in `GUI/gui.h` and the `GUI/gui_*.cpp` files. This is the widget toolkit the whole UI is
built on. Understanding its two contracts — the **element tree** and the **single GUI thread** —
is required before touching any screen.

## The element tree

Everything visual derives from **`GuiElement`** (`gui.h:177-424`). It owns geometry (`width`,
`height`, `xoffset`/`yoffset`, alignment), visual state (`alpha`, `scale`, `angleDyn`), input
state (`state` ∈ {`STATE_DEFAULT`, `STATE_SELECTED`, `STATE_CLICKED`, `STATE_HELD`,
`STATE_DISABLED`}), an array of up to 6 `GuiTrigger*` input bindings, a `parentElement`, and an
optional `UpdateCallback`. The two virtual methods every widget overrides are:

- `virtual void Draw()` — render yourself (called every frame by the GUI thread).
- `virtual void Update(GuiTrigger *t)` — respond to one controller's input this frame.

`GetLeft()`/`GetTop()`/`GetAlpha()`/`GetScale()` compose with the parent's values, so position,
fade and scale cascade down the tree (this is how whole windows slide/fade in and out via
`SetEffect(...)`, `gui.h:291-319`, using the `EFFECT_*` flags at `gui.h:114-125`).

**`GuiWindow`** (`gui.h:436-497`) is the container: it holds `std::vector<GuiElement*> _elements`
and implements `Append`/`Insert`/`Remove`/`RemoveAll`, plus `Draw()`/`Update()` that fan out to
children and `MoveSelectionHor/Vert` for pad navigation. A screen is a `GuiWindow` subclass that
appends its buttons/images/text in the constructor. `GameBrowseMenu` is exactly this
(`class GameBrowseMenu : public GuiWindow`).

Concrete widgets (all in `gui.h`):

- **`GuiImage`** (`:500`) — draws a `GuiImageData` (decoded texture) or a solid color. Supports
  angle, tiling, widescreen squash, grayscale, stripe, skew. Game covers are `GuiImage`s backed
  by `GuiImageData` from `LoadCoverImage`.
- **`GuiText`** (`:602`) — FreeTypeGX text with size/color/style/wrap/scroll; `SetPresets()` sets
  shared defaults. Localized strings come via `tr()`.
- **`GuiButton`** (`:742`) — composite: default/over/hold/click **image**, **icon**, and up to 3
  **labels** per state, plus per-state **sounds** and a **tooltip**. Exposes
  `sigslot::signal3<GuiButton*, int, const POINT&> Clicked` / `Held` (`:841-842`) — buttons
  communicate by **signals/slots** (`sigslot.h`), not callbacks-by-pointer. Screens connect a
  button's `Clicked` to a member slot.
- **`GuiTooltip`** (`:714`), **`GuiKeyboard`** (`:870`), and in separate files the view widgets:
  `GuiGameList`, `GuiGameGrid`, `GuiGameCarousel`, `GuiBannerGrid` (the four browser layouts,
  `LIST_MODE`/`GRID_MODE`/`CAROUSEL_MODE`/`BANNERGRID_MODE`), plus `GuiOptionBrowser`,
  `GuiCheckboxBrowser`, `GuiScrollbar`, `GuiSearchBar`.

The four game-view widgets share the abstract interface in `gui_gamebrowser.h` and are
constructed from the current `gameList`. The selected index is read back via
`GetSelectedOption()` (see `GameBrowseMenu::GetSelectedGame()`).

## The single GUI thread (the hard contract)

`menu.cpp:94` runs `UpdateGUI` on one `LWP_PRIO_HIGHEST` thread. Per frame it:

```
UpdatePads();
mainWindow->Draw();                 // + DrawTooltip
for i in 0..3: pointer[i]->Draw();  // wiimote cursors
for i in 0..3: mainWindow->Update(&userInput[i]);
Menu_Render();
```

Because `Draw()`/`Update()` walk `_elements` continuously, **any mutation of the tree from
another thread must bracket the change** with:

```cpp
HaltGui();                 // suspends the GUI thread and waits until it's parked
mainWindow->Append(x);     // or Remove / SetImage / rebuild the browser
ResumeGui();               // resume rendering
```

`HaltGui`/`ResumeGui` are at `menu.cpp:65-87`; they gate on the `guiHalt` flag and spin on
`LWP_ThreadIsSuspended`. You can see the idiom in `GameBrowseMenu::OpenClickedGame`
(`GameBrowseMenu.cpp:1908-1913`, `:1977-1982`) where the search bar is removed/re-appended, and
everywhere a modal prompt is appended. **Rule: never mutate `mainWindow` or a live element's
backing image/data without holding the halt.** Fine-grained critical sections can instead use the
per-element `LOCK(e)` macro / `SimpleLock` (`gui.h:425-433`).

`GuiElement::SetState(STATE_DISABLED)` + `SetAllowDim(false/true)` is how a screen freezes itself
while a modal runs (again visible in `OpenClickedGame`).

## Modal prompts

A modal is a `GuiWindow` appended to `mainWindow`; it exposes a blocking `int Run()` that spins
its own loop reading the shared `userInput[]` until the user dismisses it, then returns a choice
code. `GameWindow` and `BannerWindow` (in `prompts/`) are the per-game detail dialogs opened from
the browser. This is the standard way to get a yes/no/choice from the user without leaving the
current screen.

## Assets: Resources + themes

Images and sounds are **named**, not loaded by path, through the `Resources` facade
(`themes/`):

- `Resources::GetImageData("nocover.png")` → `GuiImageData*` (`LoadCoverImage.cpp:56`).
- `Resources::GetFile("button_click.ogg")` / `GetFileSize(...)` → raw embedded blob
  (`menu.cpp:175-178`).

Resolution order: a user theme directory (`Settings.theme_path`) overrides the **built-in**
asset of the same name. The built-in set is the table in `themes/filelist.h`, which maps each
name to a blob compiled into the binary from `data/`. So the correct way to add a new piece of
UI art is: add the asset to `data/` + `filelist.h` as a built-in (themeable) name, then request
it by name — never hardcode an absolute path. (`LoadCoverImage` is the one place that *does*
build paths, because covers are user content keyed by game ID — see `BROWSE_AND_LAUNCH.md`.)

Localized UI strings go through `tr("...")`, backed by the language files
(`Settings.language_path`); user-visible text should be wrapped in `tr()`.
</content>
