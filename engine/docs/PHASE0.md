# Phase 0 close-out: visual inventory and design tokens

Phase 0 establishes what "faithful recreation" means before any UI code.

## Deliverables

| Deliverable | File | State |
|---|---|---|
| Asset inventory (the only reused material) | `ASSET-INVENTORY.md` | 169 PNGs, 856 KB, dimensions per file |
| Design tokens | `../app/chrome/styles/tokens.css` | palette, type scale, layout, motion |
| Chrome parity checklist | `CHROME-PARITY.md` | bars, tabs, menus, 27 screens, input, assets |
| Browser plan | `BROWSER-PLAN.md` | phases, architecture, risks |
| Delivery scheme decision | `BROWSER-PLAN.md` | private `brochure://` scheme, no TCP port |
| WPE engine facts | `TEST-APP-PROMPT.md` | what the app must know |

## How the look was measured

- Stock CSS values were read as *measurements only* (colours, type sizes,
  bar heights, transition timings). No stock CSS is reused.
- The stock PNG set was inventoried with its pixel dimensions.
- The stock animation timings module gave the motion constants:
  page/overflow 300 ms, sheets 450 ms, lists 200 ms, title bar 100 ms,
  micro-interactions 150 ms, curve `cubic-bezier(0.1, 0.5, 0.25, 1)`.
- Layout targets are expressed at design-unit 9 (720x720 Classic).

## Decisions recorded

1. Full rewrite: only the look and the PNGs are reused.
2. Chrome runs as a WPE view; the app serves it from a private custom URI
   scheme (`brochure://chrome/`) registered through
   `webkit_web_context_register_uri_scheme`, so no other app can read it and
   no listening socket exists.
3. Controller is native ES modules, screens lazy-loaded with dynamic
   `import()`.
4. Tabbar is a separate WPE view for independent animation.

## Exit criteria

- [x] Every stock subsystem has a checklist row.
- [x] The reusable assets are enumerated and measured.
- [x] The palette, type scale, layout constants and motion values are captured
      as our own tokens.
- [x] The delivery mechanism and module strategy are decided.

## Next

Phase 1: native shell (group, touch session, VKB), the private chrome scheme,
the message-handler bridge, and the engine client - ending with a URL field
that opens a page view.
