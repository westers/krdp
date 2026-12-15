# Farside on the Mac: the login window

After a restart, with nobody at the Mac, you can connect the Farside client, see the login window, type your password and carry on in the same client session. A logout returns the session to the login window.

This document describes what the code does. The last section lists what has not yet been tried on a real Mac.

## What gets installed

`scripts/mac/farside-services.sh install` copies the build to `/Library/Application Support/Farside/bin/`. The copy holds:

- `farside-console-host` (the broker),
- `farside-worker.app` (the worker),
- `Frameworks/` (every library the two programs load, including Qt and OpenSSL),
- `qt.conf`.

Everything is owned by `root:wheel` and nobody else can write it. The build bundles the libraries (`scripts/mac/farside-bundle.sh` runs inside the build), so nothing needs Homebrew at run time. The programs ignore `QT_PLUGIN_PATH`, `DYLD_*` and the OpenSSL config and module folders from the environment, and the two root launchd jobs set the same pins in their own environment (see "Paths baked into the libraries").

Next to `bin` the script keeps what a way back needs, all in `/Library/Application Support/Farside`:

| Folder | Holds |
|---|---|
| `bin.prev` | the copy that was installed before the last install (one copy) |
| `plists.prev` | the three plists that belong to `bin.prev` |
| `bin.rejected` | the build a failed install or a rollback took out (until the next successful install) |

Three launchd jobs are written:

| Label | Kind | Runs as | Loads |
|---|---|---|---|
| `io.github.westers.farside.console-host` | LaunchDaemon, `/Library/LaunchDaemons` | root | at boot, listens on port 3391 |
| `io.github.westers.farside.worker` | LaunchAgent, `/Library/LaunchAgents` | the signed-in user | at every login (Aqua session only) |
| `io.github.westers.farside.worker.loginwindow` | LaunchAgent, `/Library/LaunchAgents` | root | in the LoginWindow session only |

`install` loads the daemon and the Aqua agent. It never loads the login-window agent: that one loads at the next login window (log out, or restart the Mac).

## Install, in this order (Steve)

1. Build the signed build through your build helper: start `~/farside-build-helper.sh` on the Mac, then request `build` (from the other computer: `scripts/mac/farside-build-request.sh build`; the Mac is `FARSIDE_MAC_HOST`, default `westers@192.168.48.20`).
2. `scripts/mac/farside-services.sh check-libs` (no sudo). It must print `check-libs: ok`.
3. `scripts/mac/farside-services.sh check` (no sudo). It verifies the signatures of the broker, the worker app and every library, scans the libraries and symbolic links (the same scan as `check-libs`), looks at the entitlement of the worker (see "Signing and library validation") and, when run as root, that the certificate and key files exist. It must print `check: ok`.
4. `sudo scripts/mac/farside-services.sh install`.
5. Read the install output. A good install prints, in this order:
   - `install: allow-list written with <your account>` (first install only; later `install: allow-list kept`),
   - `install: <account> is not logged in; the worker loads at the next login` (only when nobody is signed in),
   - `install: verified: the daemon runs, port 3391 answers, the worker agent runs.` (the last part only when the account is signed in),
   - `install: done. ...`.

   `done` is printed only after the verification passed. Also look at the broker log (`/var/log/farside/console-host.log`).

If a library would load from a folder that root does not own, or that group or others can write, `check` and `check-libs` print `ERROR: ...` on stderr and exit 1, and `install` refuses before it changes anything. The same holds for a symbolic link that is absolute, leaves its bundle or points nowhere. Relative links inside a bundle (frameworks use them) are fine.

`install` stages the copy in `bin.new`, verifies it (owner, permissions, signatures, same designated requirement as the build, same library scan) and only then stops the jobs and swaps the folders. A refusal before that leaves the installed copy and the jobs as they were.

### Settings

Settings go through the environment, and sudo drops them, so pass them with `env`:

    sudo env FARSIDE_LOCK_ON_DISCONNECT=off scripts/mac/farside-services.sh install

| Variable | Default | Meaning |
|---|---|---|
| `FARSIDE_BUILD` | `~/dev/farside-spike/m2/build/bin` of the owner | the build folder `check` and `install` read |
| `FARSIDE_ADDRESS` | `0.0.0.0` | the address the broker listens on |
| `FARSIDE_CERT`, `FARSIDE_KEY` | `/private/var/root/farside-test/server.crt` and `.key` | the broker's TLS certificate and key; they must exist (a root run of `check` and `install` fails without them; a normal user cannot see that folder, so only root checks) |
| `FARSIDE_LOCK_ON_DISCONNECT` | `on` | `off` turns the lock when the last viewer leaves off |
| `FARSIDE_OWNER` | `$SUDO_USER` | the account the install is for (`FARSIDE_OWNER` wins over `SUDO_USER`) |
| `FARSIDE_PORT` | `3391` | the broker port that the verification and the connected-client check look at; it must be the port the broker listens on |
| `FARSIDE_FORCE` | unset | `1` lets `install`, `rollback` and `uninstall` go on with a client connected |

Other verbs: `render` (shows the three plists, changes nothing), `status` (what launchd knows, the binary folders and the log tails, changes nothing; works over ssh as a normal user, root-only logs need `sudo`).

### When a client is connected

`install`, `rollback` and `uninstall` stop the broker. A connected client is dropped, and the worker locks the Mac when its client goes. So these three verbs refuse while an established TCP connection exists on the broker port and print:

    a client is connected on port 3391; install would drop it and the Mac would lock. Nothing was changed. Disconnect the client first, or run again with FARSIDE_FORCE=1 (sudo env FARSIDE_FORCE=1 scripts/mac/farside-services.sh install)

With `FARSIDE_FORCE=1` they go on and say so. The check is skipped when the broker is not running.

### Verification and automatic restore

After it starts the jobs, `install` checks, for up to 10 seconds, that

- the daemon runs (`launchctl print system/io.github.westers.farside.console-host` shows `state = running` and a pid),
- the port answers (a TCP connect to `127.0.0.1:3391`),
- the Aqua agent runs, when the owner is signed in.

If this fails, or if anything else fails after the first job was stopped (a file cannot be written, the allow-list, a plist, launchd refuses a bootstrap), the script restores the previous build by itself: it stops the jobs, puts `bin.prev` back as `bin` (the new copy goes to `bin.rejected`), puts the three plists from `plists.prev` back, starts them and verifies them again. The last lines it prints say which build runs:

| Last lines | Meaning |
|---|---|
| `THE PREVIOUS BUILD RUNS AGAIN ...` and `next: ... sudo scripts/mac/farside-services.sh install` | the new build was rejected, the old one runs and passed the same verification |
| `THERE WAS NO PREVIOUS BUILD: Farside is stopped and its plists are removed, as before this run.` | a first install failed; nothing runs, as before |
| `THE PREVIOUS BUILD IS NOT RUNNING and could not be put back automatically.` followed by the exact `sudo launchctl ...`, `sudo mv ...` and `sudo cp ...` commands for what is on disk now, and last `sudo scripts/mac/farside-services.sh status` | even the restore failed; run those commands as root, in that order |

A failed install exits non-zero. Before the first job is stopped the script only refuses and says "nothing was changed" or "nothing was installed".

### rollback

`sudo scripts/mac/farside-services.sh rollback` does the same restore on demand. It stops the jobs, moves `bin` to `bin.rejected`, moves `bin.prev` to `bin`, puts the saved plists back, starts and verifies them, and prints `rollback: done.` It refuses when there is no previous copy (`rollback: there is no previous copy to go back to ... nothing was changed`), also after an automatic restore that used it (the restore moves `bin.prev` back to `bin`), and when a client is connected.

## After every restart

1. From another computer: `ssh <account>@<the Mac>` and give the account password. The Mac answers `System successfully unlocked`. FileVault must be unlocked first: nothing of Farside runs before that.
2. About 3 s later the broker listens on port 3391. Connect the Farside client with your account and password.
3. The client shows the login window. Click the password field, type the password, press Return.
4. The picture stops for a few seconds while the Mac signs in, then your desktop appears in the same client session.

## Who may connect at the login window

Only accounts in `/Library/Application Support/Farside/login-window-users`, one name per line, `#` for comments.

- `install` creates the file once, from the installing account (`FARSIDE_OWNER`, else `SUDO_USER`). It never rewrites it. Later changes are made by hand, as root.
- The file and its folder must belong to root and must not be writable by group or others. A missing, empty or unsafe file admits nobody, and the refusal says so. A link in place of the file is refused.
- Names are turned into user ids each time a client connects, so a renamed or new account is picked up at the next connect. The file itself is read again when it changes. A client that is already connected is not removed when you edit the list.
- User id 0 is never admitted. A root login is not served.
- When somebody is signed in at the console, only that user may connect, as before.
- At sign-in the account that is connected must be the user who signs in. If another user signs in, the client is refused.

## What happens at the login window

- The broker gives the login-window worker up to 45 s to be ready after a sign-in or a logout. After that the client is refused with a message to connect again.
- The login-window worker waits while there is no login window on the console or no display yet, and logs it once. It ends itself (exit 0) when a user owns the console, and launchd then does not restart it. The next login window loads it again. It never shows a user's desktop and it never locks the screen.
- The first picture waits about 1.5 s so the display size can settle.
- Input at the login window (keys, pointer) is posted by a small helper process. The helper runs as the user id of the console session, because the login window drops input that a normal CGEvent post sends. The worker allows it 400 ms to answer each post and 3 s to start. A helper that hangs or dies is replaced. When a helper is replaced, and when the console changes hands, keys that are still held are released. In the signed-in session and at the lock screen the worker posts input itself, without the helper.
- Drag at the login window is posted as a move. A password does not need more.

## Locking

- A real disconnect locks the Mac about 1 s after the last viewer leaves (when a user is signed in; `FARSIDE_LOCK_ON_DISCONNECT=off` turns this off).
- A client that stays connected but is not viewing (a standard RDP client that is minimised) does not lock the Mac. This needs worker wire 25: the broker and the worker must come from the same build. `install` copies both together; do not mix them.

## Two passwords

The client asks for the account password and the broker checks it. The login window then asks for it again. Neither is ever logged. Wrong passwords at the login window count towards macOS's own failed-login rules.

## The pointer

The worker (both seats) tries to read the Mac's live cursor when it starts, once. If that works, it captures the screen without the pointer and sends the cursor's shape to the client, which draws the pointer itself, so the pointer does not lag behind the video. The log says `Cursor: drawn by the client (source: ...)`. If the cursor cannot be read, the pointer stays in the picture and the client shows none of its own, as before; the log says `Cursor: in the picture (...)`. If reads stop working for 2 seconds in a row later, the worker goes back to the picture once and logs it. The trade-off: a second client that only views sees no pointer at all, and a person using the Mac's own mouse is not shown to the remote client (the client draws only its own pointer), the same as on the Linux hosts. Whether the login window can read the cursor is decided by this run-time check on each Mac.

## Limits

- Home network or VPN only. The broker listens on `FARSIDE_ADDRESS` (default every address).
- No clipboard, sound or resize at the login window. Fast user switching with two users signed in is not supported.
- The root copy is about 222 MB, and `bin.prev` holds the same again (and `bin.rejected` a third copy after a failure).
- Names the allow-list cannot hold: letters, digits, `_`, `.`, `-`, at most 31 characters, and the first character is not `.` or `-`. When `install` has to create the allow-list it refuses any other account name. An allow-list that already exists is not rewritten, so it is not checked against that rule.

## Logs

| File | Written by |
|---|---|
| `/var/log/farside/console-host.log` | the broker |
| `/var/log/farside/worker-loginwindow.log` | the login-window worker |
| `~/Library/Logs/Farside/worker.log` | the worker in the signed-in session (the installing user's home) |

They hold events and return codes. They never hold key codes, typed text or passwords. The first lines of `worker-loginwindow.log` after a login window appears should be "Waiting for the login window..." or "No display yet..." and then the hello to the broker. A restart loop there is a fault: launchd restarts a crashed worker at most every 10 s. The two files in `/var/log/farside` are readable by root only.

## Recovery with ssh only

You are away from the Mac and have only ssh. Log in as the account that installed Farside. Every step below is a script verb or a plain `launchctl`, `ps` or `kill` command.

1. Look first: `scripts/mac/farside-services.sh status`. It shows what launchd says about the daemon and the Aqua agent, the plists, `bin`, `bin.prev` and `bin.rejected`, and the last 15 lines of each log (a log that only root can read says so; use `sudo scripts/mac/farside-services.sh status`).
2. Go back to the previous build: `sudo scripts/mac/farside-services.sh rollback`. If a client is connected and you want it dropped: `sudo env FARSIDE_FORCE=1 scripts/mac/farside-services.sh rollback`. It prints which build runs at the end.
3. Stop the broker and the Aqua worker, without removing anything:

        sudo launchctl bootout system/io.github.westers.farside.console-host
        sudo launchctl bootout gui/$(id -u)/io.github.westers.farside.worker

   (Use `gui/<uid>` of the signed-in account if you are not that account.) A job that is booted out stays stopped until the next `install` or `rollback`, until the next restart (the daemon) or until the next login (the Aqua worker).
4. Find and stop a login-window worker that loops: `pgrep -f "farside-worker --seat login-window"` prints its pid, `sudo kill <pid>` stops it. It exits 0 on that signal, which launchd does not restart; the next login window loads it again. A crashed one is restarted at most every 10 s, and it never locks the Mac or signs anyone out; read `/var/log/farside/worker-loginwindow.log` with `sudo tail -n 50 /var/log/farside/worker-loginwindow.log`.
5. Turn locking off, for example when the Mac locks again and again after a disconnect:

        sudo env FARSIDE_LOCK_ON_DISCONNECT=off scripts/mac/farside-services.sh install

   This installs the same build with the lock switch off in the Aqua worker's plist. Run it again without the variable to turn locking on.
6. Read the logs: `sudo tail -n 50 /var/log/farside/console-host.log`, `sudo tail -n 50 /var/log/farside/worker-loginwindow.log` and `tail -n 50 ~/Library/Logs/Farside/worker.log`.
7. Remove everything Farside started: `sudo scripts/mac/farside-services.sh uninstall`. It keeps the allow-list and the logs, and it removes `bin` and `bin.prev`.

### Rollback by hand

If `rollback` itself cannot run, do what it does. As root, with `<uid>` the signed-in account's user id:

    sudo launchctl bootout system/io.github.westers.farside.console-host
    sudo launchctl bootout gui/<uid>/io.github.westers.farside.worker
    cd "/Library/Application Support/Farside"
    sudo mv bin bin.rejected
    sudo mv bin.prev bin
    sudo cp -p plists.prev/io.github.westers.farside.console-host.plist /Library/LaunchDaemons/
    sudo cp -p plists.prev/io.github.westers.farside.worker.plist /Library/LaunchAgents/
    sudo cp -p plists.prev/io.github.westers.farside.worker.loginwindow.plist /Library/LaunchAgents/
    sudo launchctl bootstrap system /Library/LaunchDaemons/io.github.westers.farside.console-host.plist
    sudo launchctl bootstrap gui/<uid> /Library/LaunchAgents/io.github.westers.farside.worker.plist

**Do not run `uninstall` first.** `uninstall` deletes `bin` and `bin.prev`, which is the copy you want to go back to. The login-window agent loads by itself at the next login window.

## Uninstall

`sudo scripts/mac/farside-services.sh uninstall` stops the daemon and the Aqua agent, removes the three plists, then removes `bin`, `bin.prev`, `bin.rejected` and `plists.prev`. It keeps the allow-list and the logs. It validates its arguments like `install` does. When it is run from a root login shell without sudo, it takes the account of the console user (`stat -f %Su /dev/console`, checked against the same name rules) to find that user's Aqua agent; `install` does not accept that and wants `sudo` from the account or `FARSIDE_OWNER`.

- If a job stays loaded, the binaries are kept, the script says `STILL LOADED`, names the `launchctl bootout` command and exits 1. Run it again afterwards.
- The login-window job lives in the LoginWindow session, which `launchctl` cannot address from a shell. If a login-window worker is running, `uninstall` prints its pid and `sudo kill <pid>`. Its plist is removed, so it is gone at the next login window anyway.

## Signing and library validation

The worker is signed with the hardened runtime (`--options runtime`), and every library in its bundle is signed with the same identity, inside-out, by `farside-bundle.sh` (libraries first, then every Mach-O file inside a framework, then the framework folder). The broker is signed without the hardened runtime and without entitlements.

macOS library validation lets a hardened process load only libraries signed by Apple or by the same team id. The entitlement `com.apple.security.cs.disable-library-validation` switches that off; for a root process it lets any unsigned code that gets loaded run as root.

**What applies today:** the signing identity is `Farside Local Signing`, made by `scripts/mac/make-signing-identity.sh` with `openssl req`: a self-signed certificate with only a `CN`. On the Mac the signed worker reports `Authority=Farside Local Signing`, `TeamIdentifier=not set`, `flags=0x10000(runtime)` and carries `com.apple.security.cs.disable-library-validation`. Without a team id library validation cannot pass for the bundled libraries, so the entitlement stays (`server/mac/worker.entitlements`) and `check` prints one line:

    WARNING: the worker in the build folder is signed with com.apple.security.cs.disable-library-validation (the signing identity has no team id, ...)

This is a decision for Steve: with a certificate that has a team id (an Apple Developer certificate) build with `-DFARSIDE_SIGNING_HAS_TEAM_ID=ON`. The worker is then signed with `server/mac/worker-validated.entitlements` (no entitlements), the bundled libraries pass library validation, and `check` and `install` fail if the worker still carries the entitlement together with a team id. `check` also looks at the installed copy. The signed `MacBundleSelfContainedTest` of the helper build is the guard that the worker still starts.

## Paths baked into the libraries

The scan of load commands cannot see a path that a library compiled in. `strings` on the bundled files (unsigned build, 2026-12-13) found these strings under `/opt/homebrew`, `/usr/local` or a home folder; the two programs themselves carry none. `autotests/MacBundleSelfContainedTest.sh` lists them and fails for a file that is not in this table.

| Library | Baked-in string | Could a root process use it? | Decision |
|---|---|---|---|
| `libavcodec`, `libavdevice`, `libavfilter`, `libavformat`, `libavutil`, `libswresample`, `libswscale` (FFmpeg 9.1) | `--prefix=/opt/homebrew/Cellar/ffmpeg/9.1 ...` | no: the configure line returned by `avcodec_configuration()` is text; FFmpeg does not open its prefix | inert |
| `libvpx` | `--prefix=/opt/homebrew/Cellar/libvpx/1.17.0 ...` | no: configure line, text only | inert |
| `libcrypto.3` (OpenSSL 3.5) | `OPENSSLDIR /opt/homebrew/etc/openssl@3` (so `openssl.cnf`, `cert.pem`, `certs`, `private`, `ct_log_list.cnf`), `MODULESDIR .../ossl-modules`, `ENGINESDIR .../engines-3` | yes: `openssl.cnf` can name providers and engines to load, and OpenSSL loads provider modules and engines from these folders | neutralised: `OPENSSL_CONF=/dev/null`, `OPENSSL_MODULES=/var/empty`, `OPENSSL_ENGINES=/var/empty` (root plists, and the programs at start); `SSL_CERT_FILE=/dev/null`, `SSL_CERT_DIR=/var/empty` for the default certificate store |
| `libcrypto.4` (OpenSSL 4.1) | `OPENSSLDIR /opt/homebrew/etc/openssl@4`, `MODULESDIR .../ossl-modules` (no engines in 4.x) | yes, same as above | neutralised by the same variables |
| `libdbus-1` | `/opt/homebrew/var/lib/dbus/machine-id` and the default system bus `unix:path=/opt/homebrew/var/run/dbus/system_bus_socket` | the machine id is read as data when a bus is opened; the socket would be connected to if something opened the system bus. `libdbus` is in the bundle only because `QtDBus` is; `server/mac` has no D-Bus code | neutralised: `DBUS_SYSTEM_BUS_ADDRESS` and `DBUS_SESSION_BUS_ADDRESS` set to `unix:path=/var/empty/farside-no-bus` |
| `libfreerdp3` (3.33.1) | the install prefix `/Users/<owner>/dev/farside-spike/prefix-server` (`FREERDP_INSTALL_PREFIX`, `FREERDP_ADDIN_PATH`) | only through `freerdp_load_dynamic_addin`, which loads a channel add-in with `dlopen`. That is reached from `freerdp_load_channel_addin_entry`; Farside's sources never call it (a search of `src/` and `server/`; neither program imports a `freerdp_load_*` symbol; the channels are FreeRDP server contexts linked in). There is no environment variable that changes this path | inert (no caller); no neutraliser exists without patching FreeRDP |
| `libfreerdp3` | `FREERDP_RESOURCE_ROOT` (`KeyboardLayoutMap.json`) | no: the build has `WITH_KEYBOARD_LAYOUT_FROM_FILE=OFF` | inert |
| `libwinpr3` (3.33.1) | `<prefix>/etc` (`WINPR_INSTALL_SYSCONFDIR`) and `<prefix>/share/WinPR` | `<prefix>/etc/winpr/SAM` is read only by NTLM server authentication; Farside sets `NlaSecurity` off (TLS security only, `src/RdpConnection.cpp`), so NTLM server authentication is not used, and the build has `WITH_TIMEZONE_FROM_FILE=OFF` (time zones compiled in) | inert |
| `libfreerdp3`, `libwinpr3` | `CFLAGS: -I/opt/homebrew/include ...` | no: build configuration text | inert |
| FreeRDP optional loaders | `dlopen` of `libswscale`, `libopenh264`, `libpcsclite`, PKCS#11 modules | no: the build has `WITH_SWSCALE=OFF`, `WITH_OPENH264=OFF`, `WITH_PCSC=OFF`, `WITH_PKCS11=OFF` | compiled out |
| `libglib-2.0` | `/opt/homebrew/Cellar/glib/2.90.2/lib` and `share/locale`; `/opt/homebrew/share/:/usr/share/` (the default of `XDG_DATA_DIRS`) | the data folders are searched by code that asks for the system data dirs (GIO is not in the bundle); message catalogues are data | neutralised: `XDG_DATA_DIRS=/var/empty` |
| `libintl` | `/opt/homebrew/Cellar/gettext/1.0/share/locale` | message catalogues (`.mo` data), only after a caller binds a text domain | inert |
| `QtNetwork` | `/usr/local/ssl/`, `/usr/local/ssl/certs/` | on Unix other than macOS Qt loads root certificates from these folders; on macOS it uses the system store (Qt documentation, `QSslSocket`); the broker does not use `QSslSocket` | inert; `SSL_CERT_DIR` and `SSL_CERT_FILE` are pinned as well |

The environment variables above are in `EnvironmentVariables` of the two root plists (`io.github.westers.farside.console-host` and `io.github.westers.farside.worker.loginwindow`), next to `QT_ENABLE_REGEXP_JIT`. They are there because code in `main()` runs after the static initialisers of the libraries; the plist does not. The OpenSSL pins are also set inside the programs (`server/mac/QtPluginPin.h`), as a second layer. The other variables are set in the plists only. `autotests/MacServicesScriptTest.sh` checks that the rendered plists carry them.

## Not yet proven live

These are closed by the live gate on the Mac, not by tests.

- The signed build: the bundled libraries, the copy with `ditto`, `codesign --verify` of the copy, the hardened runtime with bundled libraries and the entitlement (the worker must start with `disable-library-validation` for the self-signed identity).
- The broker starting under launchd from `/Library/Application Support/Farside/bin` with the OpenSSL pins (`OPENSSL_CONF=/dev/null`) and the new environment pins in the plist. A broker that needs a provider from the pinned-away folders would fail at start; the install verification now rejects such a build and puts the old one back.
- The verification itself (`launchctl print` output format on this macOS, the port connect) and the automatic restore and `rollback` on a real Mac: they are tested with a fake `launchctl` only.
- The login-window agent loading at a real login window and passing its two-signal check that the login window is on the console. If that check is wrong, the worker waits for ever (visible in its log).
- A real root start in the LoginWindow session, the display count, and the first picture size.
- The input helper: the real `IOHIDPostEvent`, the privilege drop (if macOS does not return exactly one group after the drop, the helper exits with code 10, visible in the log), and the 400 ms and 3 s limits on real hardware.
- Typing the password at the login window, and the hand-over to the signed-in session (45 s limit, held keys released).
- The lock timer when the display has already gone to sleep and a not-viewing client then disconnects.
- A real `sudo` install, rollback and uninstall.
- A minimised standard RDP client does not lock the Mac. The Farside client cannot show the old fault, because it never sends a minimise.
