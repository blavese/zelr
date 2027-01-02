# Zelr

An experimental x86-64 operating system built from scratch. Zelr boots through BIOS or UEFI into a desktop with its own window manager, browser, media player and native apps. The bootloaders, kernel, TCP/IP stack, C library and applications live in this repository.

**[Download the latest ISO](https://github.com/blavese/zelr/releases/latest)** · [First boot](#first-boot) · [Compatibility](#compatibility) · [Build and test](#build-and-test) · [App SDK](sdk/README.md)

![Zelr Glass with its floating taskbar and Games menu open over the lake wallpaper](docs/glass/games.png)

## First boot

1. Create an x86-64 virtual machine. Start with 2 GiB of RAM for browsing, a blank virtual disk and the ISO attached as a virtual DVD. Use a disposable disk while testing.
2. For networking, choose a virtual Ethernet adapter such as RTL8139 with NAT. For sound in QEMU, choose Intel HD Audio.
3. Boot from the DVD. Select **zelr** on the taskbar to launch an app. If you land at the shell, enter `desktop`. Type `guide` for help.

If QEMU is already available, save the release ISO as `zelr.iso` and try a session without a persistent disk.

```sh
qemu-system-x86_64 -m 2048 -cdrom zelr.iso -boot d -nic user,model=rtl8139 -device intel-hda -device hda-output
```

The current release is an ISO. The Windows launcher from 0.232.0 contains an older build.

## Around the desktop

| Browser | Bluetooth |
| --- | --- |
| ![Browser start page with search and quick links](docs/glass/browser.png) | ![Bluetooth panel explaining that this VM has no compatible USB radio](docs/glass/bluetooth.png) |
| Search from the address bar, switch tabs, save bookmarks or open a private tab. | Select the Bluetooth symbol beside the network icon to check the adapter, scan for devices or open device settings. |
| **Device Manager** | **Solitaire** |
| ![Settings showing the virtual machine's detected devices](docs/glass/settings.png) | ![A Klondike deal with a card drawn from the stock](docs/glass/solitaire.png) |
| Open **Settings → System → Devices** to check the display, audio, storage and network hardware that Zelr sees. | Find Klondike, Blackjack, Poker and [single-zero Roulette](docs/glass/roulette.png) under **Games**. All four run locally. |

These are captures from a 1280 × 800 QEMU guest using [the desktop test](tools/glasscheck.py). That guest had networking and audio disabled.

| Action | Shortcut or control |
| --- | --- |
| Arrange windows | Drag edges to resize. **Alt+F** maximizes or restores. **Alt+Left** and **Alt+Right** tile. |
| Show the desktop | **Alt+D** hides or restores windows. Drag shortcuts onto the taskbar to pin them. |
| Adjust the display | Open **Settings → Screen**. A manual mode preview reverts after 15 seconds unless you keep it. |
| Browse | **Ctrl+L** selects the address. **Ctrl+T** opens a tab, including during video. **Ctrl+Tab** switches tabs. **Ctrl+Shift+A** searches tabs. **Ctrl+G** finds text. |
| Manage privacy | **Ctrl+,** opens preferences. **Ctrl+Shift+P** opens a private tab. Saved files and bookmarks remain after closing it. |
| Control supported YouTube video in theater mode | **Ctrl+Shift+Y** switches between the page and video. **Space** or **K** pauses, **J/L** skips, **M** mutes and **0–9** jumps to a tenth of the available range. **Ctrl+J** accepts a time such as **1:12**, an offset such as **-10** or a percentage. |
| Navigate an HLS stream | Click the timeline or use the arrows to move between available segments. **Home** goes to the start of the window and **End** returns to live. **J/L** steps between segments. |

## Compatibility

- **Web** — Zelr has its own HTML, CSS and JavaScript engines. Responsive rules can change when a window rotates or resizes. Pages can read files and blobs already in memory with FileReader, clone requests, combine cancellation signals, measure fetch and XMLHttpRequest durations, schedule idle work and check which H.264 and AAC formats Zelr can decode. The browser estimates smoothness for software decoding. HTTPS pages get a small in-memory response cache that clears on navigation. A redirect to the current URL can finish setting up a session when the server changes a cookie. On larger pages Zelr can show styled content while scripts load. Wait for the toolbar to return before interacting with it. Zelr distinguishes verification challenges from missing pages, access denials, rate limits and server errors. In Glass 80 tests, AP News opened its homepage and a live article. The homepage still used Zelr's fallback for content hidden during startup. Other checks can still fail, and some pages fall back to the original HTML. The interpreter has a faster path for numeric loops over ordinary arrays and strings. Scripts can measure a header independently of menus that overflow its borders. Grid rows keep their content height when a track value is invalid. Timer callbacks receive the window as their receiver. Uncaught timer exceptions reach page error handlers. Complex web apps may render differently or fail to run.
- **Display type and spacing** — Headings can scale above the largest bundled font up to 96 CSS pixels. Text shares a baseline across different font sizes, with line spacing above and below. Transparent sticky panels take the space reserved for headers into account when deciding whether to scroll with the article. Line breaks and drawing use the same letter widths. If a startup script hides the document or body and leaves the page blank, Zelr can reveal that container while keeping individual hidden menus and overlays out of view. Vertical flex layouts distribute spare room between items and respect automatic margins. A grid can center or right-align a group of columns, keep a label together with `max-content` or wrap it with `min-content`.
- **Embedded pages** — Up to four [iframe documents](userland/jsframerealm.h) can display text, borders, rounded corners and gradients in their own layout. Zelr supports inline HTML, blank document streams and eligible network pages, including frames inside shadow roots. A frame policy can name a DNS host, a port or a wildcard subdomain. A subdomain wildcard excludes the parent domain. Scripts run in separate JavaScript contexts and can exchange copied messages through `postMessage`. Use the wheel over an embedded page, or click inside and use the arrow keys, Page Up, Page Down, Home, End or Space. At the edge, scrolling continues on the outer page. Embedded scripts receive clicks in the scrolled viewport. They can use `scrollTo()`, `scrollBy()`, `scrollIntoView()`, vertical offsets and scroll events. A frame can load up to six classic scripts and four stylesheets from its own origin. CSS `::before` and `::after` content stays out of the child DOM. Clicking a generated label targets its element.
- **Nested examples** — A frame can show one more level of inline `srcdoc` examples. These previews render HTML and CSS without running scripts, fetching resources or accepting input. Updating `srcdoc` replaces the example. Each frame can keep up to four previews totaling 524,288 pixels. Each example can use up to 64 KiB of markup and 1,024 nodes. Content policies can disable previews.
- **Images inside frames** — Each child can try up to eight image sources, including replacements. It can show inline SVG, image data URLs and eligible images from its own origin. Image requests share the child's resource budget. The browser checks redirects before connecting and requires an image content type. It retains a bitmap up to 384 pixels on each side and exposes the original dimensions to the child. Initial image events follow `DOMContentLoaded` and precede the window load event. Changing `src` later leaves the document and scroll position intact.
- **Frame scripts** — Child scripts can use CSS selectors, `matches()`, `closest()`, `classList` and inline styles. They can enumerate attributes and read, change or delete data attributes through a live `dataset`. They can create text nodes, insert, move and remove children, and follow live `children` and `childNodes` collections. A child can update its own markup with `innerHTML`, `outerHTML` and `insertAdjacentHTML()`. Scripts inserted this way stay inert. A child can read its viewport size, measure elements with `getBoundingClientRect()` and subscribe to size changes with `ResizeObserver`. Measurements reflect the last completed layout. Before the first paint, the browser estimates the viewport and element sizes may be zero. A child can watch up to 256 targets. Deferred external scripts run in document order after parsing and before `DOMContentLoaded`. The iframe sandbox reflects a live token list. Zelr honors the `allow-scripts` and `allow-same-origin` tokens. The frame exposes `document.currentScript` and sends readiness events. Frame navigation waits briefly when all three request slots are occupied. Script, image and stylesheet requests use the embedded page as their referrer source. Loading and error messages stay inside the reserved space. Only the browser draws HTTP failure codes. A child policy can allow network parents with a standalone `frame-ancestors *`. A limited set of explicit inline policies also works with external files disabled. Each document and its combined external resources have separate 512 KiB limits. The child DOM is partial. Nested network pages and cross-origin subresources remain unsupported. Some framing and content policies block loading conservatively.
- **Controls inside frames** — Click a label, button, checkbox, radio button, selection menu or single-line text field. Use Tab and Shift+Tab to move between supported controls. Space toggles a checkbox or radio and Enter presses a button. Text, search, email, URL, telephone and password inputs support typing, selection and paste. Masked values cannot be copied or cut. The child can cancel a key or an edit, read the selection and handle input and change events. Field events stay inside the child. Scripts can still send messages to the parent. Text entry, checkboxes and menus also work with scripts disabled. Each frame can keep up to 64 editors with 1,023 bytes per value. Multiline editing and form submission inside frames remain unsupported.
- **Selection menus** — Open a menu with a click or Space. Use the arrow keys to move, Enter to confirm and Escape to close. In a multiple selection menu, Space toggles a choice and Enter closes the menu. Disabled options and disabled groups cannot be picked. Scripts can read the current choices through `options` and `selectedOptions` and inspect the original HTML defaults separately. On the outer page, `FormData` includes repeated names for multiple choices and honors controls that name their form from outside it.
- **Editing on a page** — Click inside a [contenteditable area](userland/jsedit.h) to type. Drag or use Shift with the arrow keys to select text. Ctrl+A selects the editor's contents. Ctrl+C, Ctrl+X and Ctrl+V use plain text. Pages can handle or cancel input and track the selection across styled text. This is basic text editing. Rich formatting commands, composition with an input method and full multi-line navigation are still missing.
- **Page controls** — Click the heading of an expandable section to open or close it. Sites can group these sections so only one stays open. Labels activate their associated form controls, including CSS-hidden checkboxes used for navigation menus. Toggling a checkbox updates its current state and `:checked` styling while preserving the original HTML default. Buttons can open HTML popovers. Press Escape or click outside an automatic popover to dismiss it. Scripts can also open, close and toggle panels. Placement is approximate on sites that use CSS anchors. Focused search fields and their containers can change style as you type. Pages can use `:scope` for local searches and `:has()` with chains of child, descendant and sibling selectors. Scripts can refer to connected elements by ID through `window` and update SVG classes and links through `baseVal`. Pages see links as unvisited regardless of browser history.
- **Responsive layout** — Cards can change layout with their container’s content width. Named and nested width queries support pixel, em and rem thresholds, including min-width, max-width and comparisons with width on the left. Height and style queries remain unsupported. Fixed-width tables can use column hints and the first row to keep widths stable as data loads. Short labels marked `nowrap` move together when the line runs out of room. Long words can wrap inside table cells and beside floating panels. Vertical sticky blocks follow scrolling within their parent. Inline SVGs respect their size limits, and centered header grids keep controls aligned when logos have large margins. Clipped strips with unsupported gradient masks drop negative vertical margins to keep nearby text readable. Grid tracks can mix flexible widths with automatic and percentage widths. An automatic column next to a flexible one can use spare room to keep its label together. Breadcrumbs can use leading `:is()` and `:where()` paths with child or descendant selectors and generated separators. Clipped navigation bars keep their preferred width when room permits. Columns using `minmax(0,1fr)` can shrink below the width of their content. Long identifiers in horizontally scrollable code blocks wrap to fit. Long CSS utility class names match their rules without the former 63-byte lookup cutoff. Nested flex rows keep space for controls. Buttons and blocks can derive their width from a fixed height and an aspect ratio. Positioned icons can occupy the padding of a button. Background layers can use edge offsets, calculated sizes and non-repeating gradients. Gradient lettering is painted one word at a time, so a gradient can restart at a word boundary.
- **Layers and animation** — Isolated sections keep negative layers behind their text and above their own background. The browser handles calculated stacking order and approximates a single CSS blur on images and canvases. For a single forward animation that retains its final state, it can apply the last opacity and transform immediately. This helps sites that initially hide a headline or a download link. Repeated `getComputedStyle()` reads can reuse the most recent result until the page, styles, layout or selection state changes. The preview can also show paused introductory text grouped with the main heading while scripts load or if a script stops. Other paused and repeating animations keep their underlying style. The browser does not play CSS animations frame by frame.
- **Text and fonts** — The DOM keeps Unicode in page text and attributes. The browser draws all 128 box-drawing characters, 32 block elements and 256 Braille patterns, plus 17 phonetic symbols for pronunciation guides. The [enclosed character renderer](userland/webenclosed.h) draws 160 enclosed letters and numbers and 30 numbered dingbats using the current font. Math text includes raised and lowered digits, common fractions and upper- and lowercase Roman numerals. Zelr draws accented Latin letters including Vietnamese, modern Greek, Cyrillic (U+0400 to U+045F plus U+0490 and U+0491), punctuation, menu icons and common math symbols. Korean page text uses [stroke drawings](userland/webhangul.h) for the 11,172 modern Hangul syllables and 51 compatibility letters. The browser can combine modern jamo into syllables. Japanese text uses [kana and selected kanji](userland/webkana.h), including halfwidth katakana, voiced kana written with a separate mark and common labels for reading, editing and references. The browser draws [basic Thai characters](userland/webthai.h) with combining marks. Thai shaping, word boundaries and kanji coverage are incomplete. Common icon ligatures such as `menu` and `keyboard_arrow_down` use local symbols in supported icon fonts. The browser has 130 original color emoji designs covering 214 code points. Some related emoji share artwork. Joined sequences and skin tones remain limited. Web fonts and many writing systems still have limited or missing coverage. Short text-only headings can use `text-wrap: balance`.
- **Page scripts** — If a script immediately calls a missing library or sets a property on it, Zelr can wait for an earlier deferred script before running that setup. This compatibility rule covers up to 32 initializers per page. Scripts can check link features with `relList.supports()` and iterate over class and link tokens. Typed arrays support `with()`, `toSorted()` and `toReversed()` for making edited copies. The default numeric sort uses a fixed number of passes per element type. Common numeric comparisons, updates and string indexing have faster paths. Accessors and user-defined conversions still go through the ordinary interpreter. Iterator helpers such as `find`, `filter` and `take` work on DOM list iterators. A media element and its child `track` elements share text tracks and in-memory cues. External captions and subtitle painting remain unsupported.
- **Flexible layouts** — A scrollable flex row can shrink its text column next to a fixed gutter. The layout engine counts breaks allowed by `overflow-wrap: anywhere` when measuring the narrowest width, including in pre-wrapped code.
- **Component styles** — Sites can use `color-scheme` and `light-dark()` to choose colors for a page or a section, including colors stored in CSS variables. Stylesheets built with `insertRule()` can include selection, placeholder and marker rules. Zelr keeps those rules available to scripts without painting the pseudo-elements or applying their styles to the underlying text.
- **Binary streams** — Pages can read a Blob in 64 KiB chunks, pass a stream through a transform, and consume the result with a Response. Cloning a streamed response gives each reader its own bytes. The five Response readers buffer up to 16 MiB per streamed body. Streaming uploads and BYOB readers are still unsupported.
- **Compressed streams** — Pages can use `CompressionStream` and `DecompressionStream` with gzip, deflate and raw deflate. Zelr buffers input and returns the result on close. Compression accepts up to 2 MiB, with a small allowance for headers on decoding. Decompression checks the wrapper checksum and caps output at 4 MiB.
- **WebAssembly** — The [JavaScript API](userland/jswasm.h) accepts byte buffers and buffered `application/wasm` responses. The exports getter on `WebAssembly.Instance.prototype` checks the instance, and exported functions report their index and parameter count. Scripted iframes and workers each have their own WebAssembly objects and keep their shorter execution deadlines. A [checked interpreter](userland/wasmcode.h) decodes each module once and handles 32-bit and 64-bit integers, floats, SIMD operations such as widening loads, comparisons, saturated arithmetic, shifts and dot products, function imports, shared tables and globals, passive data and passive function elements. Memory and table imports with a required maximum accept only objects with a declared maximum within that limit. Modules can initialize, copy and size table entries with `table.init`, `table.copy` and `table.size`, and discard element segments with `elem.drop`. The loader validates UTF-8 names directly in the module bytes, reads function indices in batches, keeps local table entries compact and checks constant data segments before copying them into memory. JavaScript uses BigInt for i64 values. Modules can use up to 2 MiB of input, 16,384 functions, 1,048,576 internal instruction slots, one table of 16,384 entries and one memory of up to 64 MiB within the page budget. Calls see any memory growth that occurs while converting arguments. Refresh views after memory grows because old views keep the previous buffer. Execution has time and work limits. Functions return at most one value. Direct and indirect tail calls reuse the current activation. Growing a table fills its new slots in one operation. Overlapping copies preserve cached functions and explicit references. A defined table can start with the same function, null reference or immutable imported reference in every slot. Active and passive element segments can initialize tables with null references, functions and values from immutable global imports. Dropping a segment affects only that instance. Global initializers and active segment offsets support bounded i32 and i64 addition, subtraction and multiplication using constants and immutable imports. Modules can read, write, grow and fill reference tables, use reference locals and select between references. Functions can pass `externref` and `funcref` parameters and results across the JavaScript boundary. Reference globals can use `ref.null`, `ref.func` or an immutable imported global as an initializer. JavaScript can share mutable `WebAssembly.Global` objects with a module using `externref` and `anyfunc`. The interpreter checks typed selections and supports the 20 relaxed SIMD instructions, including multiply-add and dot products. Threads remain unsupported. Large animations can take time to start.
- **Reading** — Press **F9** on an article or blog for a centered column with larger type. Press it again to return to the original layout and scroll position. The browser uses the loaded document and opens ordinary links directly. Switch back for forms and other interactive controls. It looks for an article or main section and falls back to the page body, so unrelated content may remain on some sites.
- **Pictures** — Pages can wait for image decoding and handle load failures. Scripts can load page-owned image blobs into detached images and draw them on a canvas. The browser prioritizes visible images, shares repeated raster images on a page and displays background images on inline elements. Transparent SVG icons blend with the page behind them. Shapes can use percentage coordinates in nested viewports, and SVGs can stretch, fit or crop with `preserveAspectRatio`. SVG fills can use simple embedded class rules and local linear gradients with up to 32 color stops. Radial gradients and patterns in SVGs still use a flat fallback. CSS variables can hold embedded logos and background images. A box can layer up to four gradients around one image. WebP images can span up to 8,192 pixels per side within a 16,777,216-pixel budget. Large galleries still have memory and image count limits.
- **Tabs** — Up to eight open tabs keep their documents, form entries, scroll positions and scripts in memory. Background tabs pause playback and script execution. A link opened in the background loads on first selection. Reopening a closed tab restores its navigation history without recovering its form entries. Links within a page and Back/Forward between states of the same document work without fetching it again.
- **Streaming** — The player supports H.264/AAC in compatible HLS streams. It tracks resolution changes, skips late frames when needed and retries audio samples the device could not accept. Software decoding can drop frames under heavy load. Live seeking depends on the segments the server still offers. Media requests take priority over queued background reports. YouTube verification can interrupt playback after about a minute or block an earlier seek. If YouTube refuses a jump while the previous position is still buffered, Zelr tries to resume there. Use **Open page** to look for a site prompt. **Reload video** reopens the watch page. To revisit the last ten buffered seconds, use **Replay 10s** or **R**. In a larger player, click the blue bar on the verification screen to replay any part of the longest continuous stretch of buffered audio and video. These controls can only play data the site has already sent. On a live Twitch channel, choose **Watch live** or click the preview to open the player. Availability depends on a working playlist and compatible rendition. Past broadcasts remain preview-only.
- **Display** — Window surfaces support up to 8,294,400 pixels with a 4096-pixel limit per side, including 3840 × 2160 and 2160 × 3840. The adapter must expose the mode and have enough video memory. Automatic fit depends on host support.
- **Hardware** — Use virtual Ethernet for the most predictable network setup. Physical RTL8852BE Wi-Fi is still in development. Bluetooth Classic keyboard and headphone support depends on a compatible USB radio and device firmware. Pairing on physical devices remains experimental. A VM needs access to a supported radio to scan.
- **Daily use** — Keep backups and use a test environment. Hardware coverage, browser compatibility and isolation are still evolving.

## Build and test

The build uses Bash, Zig and Python 3. The ISO builder runs the build and writes `build/zelr.iso`. QEMU is needed for the guest checks.

```sh
python tools/mkiso.py
bash run.sh -T
```

For targeted checks, run the scripts from the repository root. The media tests use a local server and capture the sound to a file.

```sh
python tools/livetabs.py --stress
python tools/webimages.py
python tools/httpstatus.py
python tools/frameweb.py
python tools/framescroll.py
python tools/frameimages.py
python tools/framecontrols.py
python tools/frameedit.py
python tools/frameselect.py
python tools/framecontent.py
python tools/dropdowncheck.py
python tools/webcontrols.py
python tools/formrender.py
python tools/editcheck.py
python tools/componentcheck.py
python tools/gradientcheck.py
python tools/webassemblycheck.py
python tools/wasmstartup.py
python tools/wasmnames.py
python tools/wasmtable.py
python tools/wasmsimd.py
python tools/popovercheck.py
python tools/firstpaint.py
python tools/stickycheck.py
python tools/reflowcheck.py
python tools/glasscheck.py --uhd
python tools/glasscheck.py --portrait
python tools/msecheck.py --jump --percent --script-load
python tools/msecheck.py --late-seek
python tools/msecheck.py --long
python tools/playcontrols.py
python tools/playcontrols.py --moving
python tools/playcheck.py --fmp4 --long
python tools/playcheck.py --fmp4 --redirects --slow --reset-pts
```

The offline startup test times compilation and linking of a 754,073-byte module with 6,000 functions. The SIMD test builds a small module locally and compares 2,768 output bytes with saved reference results for 173 operations. The HTTP status test serves eight responses locally, including a verification page that runs a script. The first paint test delays a script on a local server and checks the heading, hidden content and page background before and after the script runs.

For an optional live test, run `python tools/rivecheck.py`. It opens vite.dev in a silent QEMU guest and checks for motion in the Rive animation. This requires network access and depends on the current homepage design.

### Inside the tree

| Area | Start here |
| --- | --- |
| Boot and hardware | [BIOS loader](bootloader/) · [UEFI loader](uefi/) · [Kernel](kernel/) · [Headers](include/) |
| Desktop | [Window manager](kernel/wm.c) · [Window server](kernel/winsrv.c) · [Settings](userland/settings.c) |
| Web and media | [Browser](userland/browser.c) · [CSS](userland/css.h) · [Stream player](userland/play.c) |
| Native software | [Applications](userland/) · [SDK guide](sdk/README.md) · [Test tools](tools/) |

To refresh the gallery, run `python tools/glasscheck.py` without arguments. Inspect the guest captures in `build/glass-*.png` before copying the selected images to `docs/glass/`.

The [development notes](docs/handbook.md) preserve the detailed history through Glass 58. The [early architecture atlas](docs/atlas/README.md) describes an older revision. For current behavior, check the source and tests above.

## License and credits

Zelr is licensed under [GPL-3.0-or-later](LICENSE). See [NOTICE](NOTICE) for attribution and separate asset terms. The lake wallpaper is [Luca Bravo's photograph of Lago di Braies](https://unsplash.com/photos/brown-house-near-body-of-water-zAjdgNXsMeg), used under the [Unsplash License](https://unsplash.com/license).
