# Progress

## Goal
Render RedFlagDeals on BB10 Classic with upright view, correct viewport, smooth
touch, no bottom bar, and no black rendering.

## Status
- DONE final build deployed/verified live:
  - Full 720x720 page viewport (no 30px bottom bar); page zoom 1.84375 => CSS
    viewport 390x390 at Classic.
  - Skia target now cleared to white every frame in
    `AcceleratedSurface::skiaClearColor`; RFD black band/background holes and
    flash between frames fixed (two live captures 1s apart identical, 0 diff).
  - Test script polling in `browser.c` changed 150ms -> 2000ms to avoid periodic
    eMMC/open stalls during touch scrolling.
  - Old known-good touch/quad geometry preserved (no DPR platform scaling).
- Live phone state: app pid 322519204 foreground, RFD loaded 1.0000, view
  720x720; screenshot `analysis/redflagdeals/final_full1.png`.
- Final hashes:
  - bar md5 `6f5a9a077bb4a8123a9654d0c87f6fdc`, STAGE_ID
    `cff9fb5dec232d579347094741a1ca34`
  - main md5 `35a96ac2d9dc30b009f98813730203df` cksum `682314967 55220`
  - libbb10engine md5 `39f4dbe10870475f6f7a8d2552baa8e6` cksum
    `4290705341 679524`
  - libWPEWebKit md5 `0a3ce1196b2a2514bb7b500ab6d3ec21` cksum
    `3421496909 103808944`
  - package + /dev/shmem/var verified equal.

## Next steps
- User to validate touch scroll feel on phone; if jitter persists, investigate
  WPE gesture controller/event pacing (not platform DPR scaling).

## Open questions
- Whether page zoom 1.84375 changes `screen.width` (still 720); viewport inner
  is 390x390 full-height.

## Session 2 fixes (2026-12-24)
- Root causes of black/corrupt rendering identified: transparent default WebView background; DDL/non-DDL GPU tile paths corrupt on QNX Adreno 225; partial damage/swapchain clears and post-navigation stale layers. Fixes: opaque white WebView background; alpha-over-white presenter shader; CPU layer tile rasterization on QNX (`SkiaPaintingEngine::canPerformAcceleratedRendering` false, DDL off); wait for tile painting in `SkiaBackingStore::Tile::update`; initialize new/reset tile textures white/transparent; full target clear when clearColor set; load-finished 1px resize nudge; removed JIT putbyval fprintf; script polling opt-in; directtouch tap/drag/fling + WPE scroll phases.
- Verified live: RFD top/scroll clean (`analysis/redflagdeals/final3_top.ppm`, `final3_scroll.ppm`, `cf1..cf4.ppm`, `cpu_seq.ppm`, `f2_seq.ppm`), tap click and swipe scroll work, ~55-65 fps render count during animation/scroll, logs free of putbyval/diagnostics.
- Final hashes: bar md5 c2cddec97656d237d058db1d933759b8 cksum 2899566464 139679807; main cksum 3042922961 55228; engine cksum 1649897756 681660; WPE cksum 29739485 103803120; STAGE f57f02aed3227d9f0c18b18d263be9e9.

## Session 3 (2026-12-24 late)
- Hybrid DOM touch forwarding + direct scroll/tap; multi-touch pinch via webkit_web_view_set_magnification; long-press word selection; browser.c real touch IDs; modal wheel redirect and overflow-y override; QNX posix_spawn direct client FD + startup barrier; RAM stage reuse marker-only.
- Verified: local page DOM touch counters, tap click, drag scroll 289, pinch scale 2.17, long-press selected SELECTABLE; RFD modal scrollY 0→140 while modal fixed; tap close removed widget; 5/5 launches healthy, 0 spawn failures; WebProcess respawn via new view worked.
- Final build: bar md5 c0061caa307be8c4e06581793cd4992a cksum 1184081435 139680249; main cksum 3670534521 55308; engine cksum 4054988895 686644; WPE cksum 2724570454 103803404; STAGE a21506fd518f586cc75269f4934e6baf.

## Session 4 smoothness (2026-12-25)
- 2 CPU tile workers on QNX; 60Hz pacing + glFinish before Screen post in presentQuad; touch timestamps from BPS and elapsed-time fling; damage-only painting reverted (caused all-white skipped frames). Verified RFD clean + swipe rapid captures (`sg1..3.ppm`, y=967, 0 black, no blank). Final bar md5 5ce2e4d34be8e56e378a16e66833d325 cksum 296856785 139683677; main 348703983 55388; engine 1442775740 687048; WPE 114686712 103807348; STAGE 1a1e5546d9f95b8d9b88811f310bad6f.

## Session 4 remediation (2026-12-25)
Reverted all Session 4 smoothness changes (glFinish/60Hz usleep pacing, 2 CPU tile workers, touch timestamp/fling changes) after live regression. Deterministic rebuild matches Session 3 hashes: main cksum 3670534521 55308; engine 4054988895 686644; WPE 2724570454 103803404; STAGE a21506fd518f586cc75269f4934e6baf; rebuilt bar md5 b8902f1b751c4697000e18167472e29c cksum 3100993295 139680249. Phone package/shmem/marker verified identical. RFD loaded, swipe scrollY 1455, top/scroll captures 0 black.

## Session 6 (2026-12-26)
Scroll smoothness: frame 62 -> 16 ms median (p90 25). Conditional wheel listener, actual-dt fling, fence skip in quad path, frameDone direct + UI suppression, removed redundant screen_post_window. Cleaned logs. Final bar md5 a49daf2cd3f3b01cd177705efdff2f7f; main 2167381893 60152; engine 2083429870 688064; WPE 3618434686 103803388; STAGE 097deb883278cd5391a80b5d62002827. Installed + verified on 9395. Branch single-pass created for the single-pass rendering experiment.

## Session 7 (2026-12-26): single-pass white screen fixed
Root cause: stale Ganesh GL state cache after raw GL tile uploads (BitmapTexture::bindAsSurface/updateContents) — single-pass dropped presentQuad()'s per-frame grContext->resetContext(), so Ganesh skipped rebinding FBO 0/viewport and drew frames into the last tile's FBO. Fix: resetContext() after raw-GL tile updates in SkiaBackingStore::Tile::update (usedRawGL guard). Also fixed presenter surface origin to kBottomLeft_GrSurfaceOrigin. Verified: start page + tall test page render and scroll correctly; frame total med 3 ms (p90 5) vs two-pass 16 ms (p90 25). Cleaned lib md5 d329bbdd0f17fadd8a31ac686805dadc cksum 3088076070 103808360; snapshots synced; .bar rebuilt.
