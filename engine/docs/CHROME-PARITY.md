# Chrome parity checklist

Status: `exact` / `approx` / `missing` / `n-a`.
Every screen is a from-scratch recreation; only the look and the PNG assets
come from the stock browser.

## Bars and chrome frame

| Item | Stock behaviour | Status |
|---|---|---|
| Title bar (favicon, title, status icons) | 40 px, slides away on scroll | missing |
| URL/address field | editable, search or URL, clear button | missing |
| Back / forward / stop / reload | animated action items | missing |
| Action bar (bottom) | tabs, back, URL, overflow | missing |
| Mini bar (collapsed URL) | 30 px, shows host while scrolled | missing |
| Tooltip bar | long-press hints | missing |
| Page load progress | thin accent line | missing |
| Private-browsing underlay | accent colour behind bars | missing |

## Tabs

| Item | Stock behaviour | Status |
|---|---|---|
| Tabbar view | separate sliding WebView, 592 px wide | missing |
| Tab rows | title, URL, close button, selection | missing |
| Tab create / switch / close | animated | missing |
| New-tab page | grid of shortcuts, recent tabs | missing |
| Tab overflow / many tabs | stack handling | missing |
| Peek gesture | finger tracking slides tabbar | missing |

## Menus, dialogs, sheets

| Item | Stock behaviour | Status |
|---|---|---|
| Overflow menu | right-side sliding menu | missing |
| Context menu | page long-press menu with header | missing |
| Application menu | Bookmarks / History / Private / New Tab | missing |
| JavaScript dialogs (alert/confirm/prompt) | chrome-styled modal | missing |
| SSL / security dialogs | warning + continue | missing |
| Download dialog and progress | chrome-styled | missing |
| Toasts | transient messages | missing |
| Find on page | input bar + results | missing |

## Screens (full-page stack)

| Screen | Status |
|---|---|
| Bookmarks (main, grid/list, tagged, edit) | missing |
| History (dates, items) | missing |
| Downloads panel | missing |
| Settings (main, general, privacy, permissions, developer, experimental, about) | missing |
| Site permissions / site exceptions | missing |
| Security details / learn more / mixed content | missing |
| Safe browsing | missing |
| Crash page / restore | missing |
| Reader mode | missing |
| Add search provider | missing |
| Select-more (multi-select) | missing |

## Input and platform

| Item | Status |
|---|---|
| Touch scrolling / tapping forwarded to page | missing |
| Virtual keyboard show/hide on focus | missing |
| Text selection handles | missing |
| Hardware keyboard / trackpad shortcuts | missing |
| Focus handoff chrome <-> page | missing |
| URL-bar expand/collapse animation | missing |
| Rotation / resize | missing |

## Assets

The stock PNG set is integrated as-is: 169 files, 856 KB
(`assets/`, `assets/dark/`, design-unit variants). Mapping each asset to its
screen is part of Phase 0.
