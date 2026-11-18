# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Standing project instructions (imported)

Canonical project memory (hosts, live service, safety rules, gotchas, roadmap), imported:

@~/dev/rdp/CLAUDE.md

Also read `~/dev/rdp/HANDOFF-CODEX.md` §7 "Key rules" (current overrides to §3), §2 (keeping shared
files in shape) and §8 "Log" (newest first = latest state). `AGENTS.md` just points to these.

## How this repo fits the workflow

- Housekeeping rule (2026-10-18): after every rollout/test/investigation, clean up old versions (keep current + ONE prior), our own test cores, merged branches and their worktrees; git is the recovery path. Full text: `~/dev/rdp/CLAUDE.md` "Housekeeping" and HANDOFF §7.
- This is Steve's fork of KDE KRdp. Remotes: `github` (Steve's GitHub, push here), `origin` (upstream
  invent.kde.org, fetch only). Work on `master`. No amend/rebase/stash on shared branches.
- `research.md` is the `OPT-###` tracker. Its current statuses are `DONE | FROZEN | OPEN | WIP |
  ABANDONED`; detailed older history lives in `~/dev/rdp/archive/research-2026-09-27-full.md`.
  Keep measured numbers, untested paths and follow-ups explicit.
- Commits use an imperative subject tagged with the item, e.g. `OPT-044 Test three-screen selected
  virtual creation` (older ones put `(OPT-044)` at the end), and a body that says what changed and why.
- When a slice lands, also add a dated line under "Fixed" in `~/dev/rdp/CLAUDE.md` and a newest-first
  entry in the HANDOFF "Log". Report honestly: what passed, what was not exercised, and numbers.
- For design-risk work, write a spec in `docs/superpowers/specs/YYYY-MM-DD-<topic>-design.md` and a
  plan in `docs/superpowers/plans/YYYY-MM-DD-<topic>.md`. Task ledgers go in
  `.superpowers/sdd/<plan>/progress.md`, which is git-ignored. Small items don't need either.
- `docs/archive/TODO_UPSTREAM_PR.md` and `docs/archive/UPSTREAM_MR_DRAFT.md` are OUTDATED (pre-2026-09-15 clean-up).

## Build

Dependencies (see `CMakeLists.txt`): Qt >= 6.9.2 (Core Quick Gui Network DBus WaylandClient Qml, plus
GuiPrivate on Qt >= 6.10), KF6 >= 6.22 (Config KCMUtils I18n CoreAddons GuiAddons
GlobalAccel), ECM, FreeRDP/WinPR/FreeRDP-Server >= 3.1, KPipeWire, XKB, Qt6Keychain,
PAM, libpipewire-0.3, libavcodec/libavutil, and PlasmaWaylandProtocols (for `BUILD_PLASMA_SESSION`).
Systemd is optional. C++20.

```bash
cmake --build ~/dev/krdp/build -j16          # main dev tree: Debug, BUILD_TESTING=ON, Unix Makefiles (removed 2026-11-14: configure it again first)
~/dev/krdp/scripts/build-kpipewire.sh        # rebuild private KPipeWire (~/dev/kpipewire) into .deps/, reconfigure+relink build/
~/dev/krdp/scripts/check-kpipewire-link.sh   # verify krdp-console-worker resolves libKPipeWire* from .deps/kpipewire
~/dev/krdp/scripts/check-stock-build.sh      # verify krdpplasmastreamer still builds against system KPipeWire
```

- `build/` points `KPipeWire_DIR`/`CMAKE_PREFIX_PATH` at `.deps/kpipewire` (exact flags in
  `build-kpipewire.sh`; back to system lib: `-UKPipeWire_DIR -DCMAKE_PREFIX_PATH=`). That script
  installs over the library the live service maps (see imported rules).
- Options: `BUILD_EXAMPLES`, `BUILD_PLASMA_SESSION` (ON); `INSTALL_DIAGNOSTIC_PROBES` (OFF: probes built, not installed);
  `KRDP_BUILD_SYSTEM_PACKAGE` (OFF, set only by `scripts/package-farside.sh`). KDE clang-format is enforced by the `.git/hooks` pre-commit.

## Tests

The autotests are QtTest/ECM executables registered by name with `add_test` in
`autotests/CMakeLists.txt` (about 200 tests; use the list of the build tree under review). Labels in
`autotests/TestLabels.cmake`: `unit` (daemon-free, safe on Hal), `loopback` (127.0.0.0/8 only, also safe on Hal),
`daemon` and `gpu` (Sol only). `docs/testing.md` has the label rules, the Sol recipe and the eight
manual Sol-only executables. `~/dev/krdp/build` was removed 2026-11-14; configure it again first.

```bash
ctest --test-dir ~/dev/krdp/build -L unit --output-on-failure          # daemon-free set (also -L loopback)
ctest --test-dir ~/dev/krdp/build -R '^VirtualSessionControlTest$' --output-on-failure   # one test
ctest --test-dir ~/dev/krdp/build -R 'Console' -N                      # list by regex
~/dev/krdp/build/bin/VirtualSessionControlTest <testFunction>           # one QtTest function directly
```

- Many tests link with `-Wl,--wrap=` (fsync, pread, pwrite, fstatvfs, openat, renameat2, fchmod, unlinkat, WTS*,
  freerdp_peer_context_free) to inject failures. Several have explicit TIMEOUTs.
- `VirtualSessionBusTest` and the PipeWire/audio tests (`PipeWireMicrophone*`, `VirtualSessionAudio*`)
  are only registered when their tools (dbus-run-session, pipewire, pw-dump, jq, wireplumber, ffmpeg,
  pactl…) are found; the audio shell tests exit 77 (skip) when the environment can't run them.
- `GuardianSignalChild`, `OwnerWatchProbe` and `ServiceOwnerChild` are test helpers, not tests.
- `scripts/check-shared-headers.sh` (read-only; exit 77 = client repo absent) checks the hand-copied files shared with
  `~/dev/krdp-client`; `docs/shared-headers.md`. `scripts/configure-sanitizers.sh BUILD_DIR` configures a separate
  ASan+UBSan test build (never `build/`; run the daemon tests on Sol only).

## Harnesses and probes

- The legacy per-user `krdpserver` (:3389) daemon, `smoke-test.sh`, the portal `streamer` example and
  `scripts/package-krdp.sh` were removed 2026-11-12; the tree before the removal is the git tag
  `archive/legacy-krdpserver`.
- `examples/`: `plasmastreamer` (`krdpplasmastreamer`, the no-client pipeline harness described in the
  imported file), `avc444probe` (`krdpavc444probe`, decodes AVC444 output
  like a client and scores PSNR), and `krdpctl-probe` (a minimal libfreerdp client for the private
  `KRDPCTL` channel: `--query`, `--apply f.json`, `--apply-seq`, `--gfx`).
- `server/` also builds `krdp-*-probe` tools; they and `scripts/probe-*.sh` are for explicitly
  authorized disposable runs on Sol only.

## Packaging

- The production `farside-server` deb is built with `scripts/package-farside.sh` from a committed
  server tree. See `~/dev/rdp/HANDOFF-CODEX.md` §7 and
  `~/dev/rdp/evidence/2026-09-29-farside-rollout/SUMMARY.md` for the current release and Hal
  rollout rules.
  Packaging commands do not themselves install packages.
- Never install only the broker or only the worker, because the internal worker wire version is paired.
- The isolated `/opt` test-package scripts (`package-console-test.sh`, `package-virtual-test.sh`) and their
  CMake options were removed (OPT-084); the git history has them.

## Architecture

**`src/` → `libKRdp`** is the reusable RDP server library, built on FreeRDP 3 server APIs.
- `Server` (a QTcpServer) creates one `RdpConnection` per client. `PeerContext` wraps the
  `freerdp_peer`.
- `AbstractSession` is the capture/input backend: `PlasmaScreencastV1Session` (KWin `zkde_screencast_unstable_v1` + `fake_input`, granted
  only to the exact executable path in the `.desktop` file's `X-KDE-Wayland-Interfaces`).
- KPipeWire does capture and AVC/HEVC/AV1 encoding in hardware or software where available.
  `VideoStream` sends AVC420/AVC444 through standard RDPGFX and private HEVC/AV1 to the own client,
  handling caps negotiation, `ResetGraphics` and surfaces. `CodecPolicy` chooses encoder and link
  response; `LinkEvidence` classifies measured capacity; `StatsReporter` supplies the stats panel.
  `SurfaceLayout` and `RemoteMonitorGeometry` handle multi-monitor.
- `InputHandler`, `Cursor`, `Clipboard`, and PipeWire audio playback, microphone and camera round out
  the session. `LayoutControl` is the private `KRDPCTL` static virtual channel that the own client
  (`~/dev/krdp-client`) uses (OPT-044).
- `src/kcm/`: System Settings KCM (host settings through the root admin helper, per-user preferences in
  `~/.config/farsideserverrc`). There is no kcfg schema (removed OPT-084): key names, validation and defaults live in
  `server/BrokerHostSettings.cpp` (host keys) and `server/BrokerUserSettings.cpp` (per-user keys); the KCM draws one
  control per key from `src/kcm/brokerhostsettings.cpp` and `src/kcm/brokerpreferences.cpp`.

**`server/` → the two system-service brokers, the capture worker and a family of helper daemons.**
- The legacy `krdpserver` user daemon (`main.cpp`, `SessionController`, `HostLayoutExecutor`, `LayoutOwner`,
  `TakeoverDetector`) is gone (tag `archive/legacy-krdpserver`). Shared helpers that stay:
  `PhysicalOutputGuard` (`kscreen-doctor` snapshot/restore, owned by the Console worker; crash recovery is the
  worker's own output-restore journal replay at start), `DisplayWakeGuard`.
- **Physical console** (`krdp-console-host` + `krdp-console-worker`, `Console*`) is a system-service
  broker. It owns the TLS/RDP transport across the SDDM greeter to seat0 Plasma handoff. A per-session
  worker captures and injects input over an authenticated Unix socket (`ConsoleWorkerWire`, versioned).
  There is one controller at a time; other connections are viewers. `ConsoleTopology*` and
  `RemoteTopology*` implement revisioned preview/apply of monitor layout (Fit, Match, Add/Remove,
  physical lease). The experimental paths stay default-OFF behind `FARSIDE_EXPERIMENTAL_CONSOLE_TOPOLOGY`
  and `FARSIDE_EXPERIMENTAL_CONSOLE_VIRTUAL`.
- **Virtual sessions** (`krdp-virtual-host` broker + `VirtualSession*`) are persistent,
  monitor-independent Plasma desktops per PAM-authenticated user. Each one runs a private
  `kwin_wayland --virtual`, bus and PipeWire, launched by `scripts/launch-virtual-session.sh` and
  `virtual-session-desktop.sh` under `krdp-virtual-guardian` (helpers `krdp-virtual-session-entry`,
  `-pam-keeper`, `-session-cleanup`, `-device-entry`). `VirtualSessionControl` is the
  list/preview-create/create/attach/detach/stop protocol (one-use preview tokens), persisted via
  `VirtualSessionJournal`/`Registry`/`Supervisor`. `VirtualInitialLayout`/`VirtualInitialBootstrap`
  = selected-screen first layout (always on since AUD-INT; the flag is gone); `VirtualResize*` = Fit.
- **Maintenance guard**: deleted 2026-09-27 (AUD-C1); the full stack is preserved under the git tag
  `archive/maintenance-guard`. The generic create-admission hook (`VirtualSessionHostController::
  CreateAdmission`, `Refusal::Maintenance`) remains but nothing in production sets it.
- Most `server/*.h` files are pure, unit-tested planners/parsers (often header-only); the
  executables wire them together.

**Other directories**: `docs/` has feature notes; `docs/superpowers/{specs,plans}` has the binding
designs (start with `2026-09-21-console-and-session-hosting-design.md` and
`2026-09-22-remote-monitor-layout-design.md`). The live KPipeWire patches are in
`~/dev/rdp/kpipewire-vaapi-fix/patches-6.6.4/` (the unused legacy `patches/kpipewire/` patch and the `po/` catalogs of
the removed `krdpserver`/`kcm_krdpserver` domains were deleted, OPT-084; the product currently ships no translations).

## Repo-specific gotchas

- The standing rule is **never** `kwriteconfig6 --notify` (README now shows the safe private-config procedure),
  because it makes every running krdpserver reload, including the live one. Never write
  `~/.config/krdpserverrc`. Test instances get their own port and `XDG_CONFIG_HOME`.
- Hosts: Hal (hal9000; live Console :3391 and Virtual :3395, there is no :3389 route) is Steve's work desktop. Sol is the disposable test host
  (Console :3391, virtual broker :3395); Buzz is the client laptop. Steve authorized Hal package
  deployments when no one is connected to Hal's RDP server, but live testing stays on Sol/Buzz.
  Consult the current HANDOFF §7 and Log before any rollout.
- The untracked `kpipewire_6.6.3*` tarballs in the repo root are not part of the tree. Leave them alone.
- AMD VAAPI encoders pad coded sizes (AV1 with no display size: 1920x1080 -> 1920x1082); rules and table in `docs/amd-encoder-padding.md`.
