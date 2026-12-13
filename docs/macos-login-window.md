# Farside on the Mac: the login window

After a restart, with nobody at the Mac, you can connect the Farside client, see the login window, type your password and carry on in the same client session. A logout returns the session to the login window.

This document describes what the code does. The last section lists what has not yet been tried on a real Mac.

## What gets installed

`scripts/mac/farside-services.sh install` copies the build to `/Library/Application Support/Farside/bin/`. The copy holds:

- `farside-console-host` (the broker),
- `farside-worker.app` (the worker),
- `Frameworks/` (every library the two programs load, including Qt and OpenSSL),
- `qt.conf`.

Everything is owned by `root:wheel` and nobody else can write it. The build bundles the libraries (`scripts/mac/farside-bundle.sh` runs inside the build), so nothing needs Homebrew at run time. The programs ignore `QT_PLUGIN_PATH`, `DYLD_*` and the OpenSSL config and module folders from the environment.

Three launchd jobs are written:

| Label | Kind | Runs as | Loads |
|---|---|---|---|
| `io.github.westers.farside.console-host` | LaunchDaemon, `/Library/LaunchDaemons` | root | at boot, listens on port 3391 |
| `io.github.westers.farside.worker` | LaunchAgent, `/Library/LaunchAgents` | the signed-in user | at every login (Aqua session only) |
| `io.github.westers.farside.worker.loginwindow` | LaunchAgent, `/Library/LaunchAgents` | root | in the LoginWindow session only |

`install` loads the daemon and the Aqua agent. It never loads the login-window agent: that one loads at the next login window (log out, or restart the Mac).

## Install, in this order (Steve, on the Mac)

1. Build the signed build through your build helper: start `~/farside-build-helper.sh` and request `build`.
2. `scripts/mac/farside-services.sh check-libs` (no sudo). It must print `check-libs: ok`.
3. `scripts/mac/farside-services.sh check` (no sudo). It checks the signatures of the broker, the worker app and every library, then the libraries again, the symbolic links and the settings. It must print `check: ok`.
4. `sudo scripts/mac/farside-services.sh install`.
5. Look at the install output and at the broker log (`/var/log/farside/console-host.log`) after it starts. Check:
   - the line `install: allow-list written with <your account>` (first install only),
   - the broker started and listens on port 3391 with no TLS or library error,
   - `bin` and `bin.prev` (the second one only after an upgrade) in `/Library/Application Support/Farside`.

If a library would load from a folder that root does not own, or that group or others can write, `check` and `check-libs` print `ERROR: ...` on stderr and exit 1, and `install` refuses before it changes anything. The same holds for a symbolic link that is absolute, leaves its bundle or points nowhere. Relative links inside a bundle (frameworks use them) are fine.

`install` stages the copy in `bin.new`, verifies it (owner, permissions, signatures, same designated requirement as the build, same library scan) and only then stops the jobs and swaps the folders. A refusal leaves the installed copy and the jobs as they were. The previous copy stays in `bin.prev`; there is one.

Settings go through the environment, and sudo drops them, so pass them with `env`:

    sudo env FARSIDE_LOCK_ON_DISCONNECT=off scripts/mac/farside-services.sh install

The others are `FARSIDE_BUILD`, `FARSIDE_ADDRESS` (default `0.0.0.0`), `FARSIDE_CERT`, `FARSIDE_KEY` and `FARSIDE_OWNER`. Other verbs: `render` (shows the three plists, changes nothing), `status` (what launchd knows and the log tails, changes nothing).

## After every restart

1. From another computer: `ssh <account>@<the Mac>` and give the account password. The Mac answers `System successfully unlocked`. FileVault must be unlocked first: nothing of Farside runs before that.
2. About 3 s later the broker listens on port 3391. Connect the Farside client with your account and password.
3. The client shows the login window. Click the password field, type the password, press Return.
4. The picture stops for a few seconds while the Mac signs in, then your desktop appears in the same client session.

## Who may connect at the login window

Only accounts in `/Library/Application Support/Farside/login-window-users`, one name per line, `#` for comments.

- `install` creates the file once, from the installing account (`SUDO_USER`, or `FARSIDE_OWNER`). It never rewrites it. Later changes are made by hand, as root.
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

## Limits

- Home network or VPN only. The broker listens on `FARSIDE_ADDRESS` (default every address).
- No clipboard, sound or resize at the login window. Fast user switching with two users signed in is not supported.
- The root copy is about 222 MB, and `bin.prev` holds the same again.
- Names the allow-list cannot hold: letters, digits, `_`, `.`, `-`, at most 31 characters. `install` refuses any other account name.

## Logs

| File | Written by |
|---|---|
| `/var/log/farside/console-host.log` | the broker |
| `/var/log/farside/worker-loginwindow.log` | the login-window worker |
| `~/Library/Logs/Farside/worker.log` | the worker in the signed-in session (the installing user's home) |

They hold events and return codes. They never hold key codes, typed text or passwords. The first lines of `worker-loginwindow.log` after a login window appears should be "Waiting for the login window..." or "No display yet..." and then the hello to the broker. A restart loop there is a fault: launchd restarts a crashed worker at most every 10 s.

## Uninstall and rollback

`sudo scripts/mac/farside-services.sh uninstall` stops the daemon and the Aqua agent, removes the three plists, then removes `bin` and `bin.prev`. It keeps the allow-list and the logs.

- If a job stays loaded, the binaries are kept, the script says `STILL LOADED`, names the `launchctl bootout` command and exits 1. Run it again afterwards.
- The login-window job lives in the LoginWindow session, which `launchctl` cannot address from a shell. If a login-window worker is running, `uninstall` prints its pid and `sudo kill <pid>`. Its plist is removed, so it is gone at the next login window anyway.

Rollback after an upgrade is by hand; no script does it. `bin.prev` holds the copy before the last install. To use it, stop the jobs (`uninstall` does that, or `launchctl bootout`), then move `bin` aside and move `bin.prev` to `bin`, and load the jobs again with `install` from the older build. A rollback to a build with another worker wire needs the broker and worker from that same build, which `bin.prev` is.

## Not yet proven live

These are closed by the live gate on the Mac, not by tests.

- The signed build: the bundled libraries, the copy with `ditto`, `codesign --verify` of the copy, the hardened runtime with bundled libraries.
- The broker starting under launchd from `/Library/Application Support/Farside/bin` with the OpenSSL pins (`OPENSSL_CONF=/dev/null`). A broker that needs a provider from the pinned-away folders would fail at start. Look at the broker log after install.
- The login-window agent loading at a real login window and passing its two-signal check that the login window is on the console. If that check is wrong, the worker waits for ever (visible in its log).
- A real root start in the LoginWindow session, the display count, and the first picture size.
- The input helper: the real `IOHIDPostEvent`, the privilege drop (if macOS does not return exactly one group after the drop, the helper exits with code 10, visible in the log), and the 400 ms and 3 s limits on real hardware.
- Typing the password at the login window, and the hand-over to the signed-in session (45 s limit, held keys released).
- The lock timer when the display has already gone to sleep and a not-viewing client then disconnects.
- Rollback through `bin.prev`, and a real `sudo` install and uninstall.
- A minimised standard RDP client does not lock the Mac. The Farside client cannot show the old fault, because it never sends a minimise.
