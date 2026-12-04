# One Applications menu for every desktop (plan)

Status: plan, not started. Written 2026-11-28 against `main` 7056d0b from a
reading of the code, after the user asked for menu entries that work like
xdg `.desktop` files and for a way to configure the menu from the desktop,
for OPEN LOOK, twm, JWM and, one day, CDE.

## 0. What the user wants

A program is listed once and every desktop shows it: the panel, olvwm's
Workspace menu, twm's and JWM's Applications menus, later CDE's. A package
such as NETHACK adds itself when it installs. The user edits the menu from
a dialog, not by hand in three files.

## 1. Where the code stands

**The panel already has the dialog.** `xserver-r6/xdm/ttpanel.c` (1,525
lines, plain Xlib, built by `xserver-r6/build.sh`, started by
`xdm/Xsession`) reads `~/.ttpanelrc`, one button per line:

    Label : icon : command

with icons `term files edit calc book load game clock mail paint tool
screen`. Without the file it uses the built-in `defaults` string
(Terminal, Files, Editor, Calc, Manuals, Load, Screen, NetHack). The right
button opens Edit..., Add after..., Remove, Move left, Move right, Add...
and Reload; Edit and Add open a dialog for the label, the command and the
icon, and every change is written back (`save_config`; comments do not
survive).

**twm and JWM carry the same menu twice, by hand.** `xdm/system.twmrc`
(installed as `/usr/x11r6/lib/X11/twm/system.twmrc` in stage 2) has menus
`main` → `apps` (13 programs) → `more` (4) and `games` (4), and a "Restart
twm" entry (`f.restart`). `jwm/system.jwmrc` (JWM 2.4.6, installed as
`/usr/x11r6/lib/X11/jwm/system.jwmrc`) repeats the same programs inside
`<RootMenu>`; a comment in each file points at the other. A user's own
`~/.twmrc` or `~/.jwmrc` replaces the system file whole.

**OPEN LOOK has no Applications menu.** `xview/openwin-menu` (installed as
`/usr/openwin/lib/openwin-menu`) is the stock Workspace menu: Terminal,
File Manager, Text Editor, Shell Tool, Clock, the XView demos, Properties,
Refresh, Exit. xmanx, manxmail and NetHack reach olvwm users only through
the panel. Two facts that make this easy:

- olvwm re-reads its menu files when their modification time changes:
  `menuFileModified()` in `clients/olvwm-4.1/usermenu.c` of the xview
  3.2p1.4 tree (lines 1797–1846; `GetUserMenu` calls it at line 633).
  A regenerated file shows at the next click, no restart.
- The olwm menu syntax takes a submenu from another file:
  `"Label" MENU /path/to/file` (OpenWindows' own `openwin-menu-programs`
  convention; the inline form is what the demos block uses). To confirm
  on the 3.2p1.4 parser before relying on it.

**JWM** can include a menu fragment: `<Include>` of a file, or of a
program's output with `exec:`, and `<Dynamic>` for a menu built when it
opens. Both are in the 2.4 line; confirm in `jwm-2.4.6/src/menu.c` and
`parse.c` (the tarball is fetched by `jwm/build.sh`, not kept).

**twm** has neither include nor dynamic menus: the file is rewritten and
"Restart twm" rereads it.

**Packages cannot register.** NETHACK (asv-games) ships no postinstall; its
button is the hard-coded default added in 444d03e.

**The session.** `Xsession` picks the window manager (`~/.wm`, else
`/etc/X11/wm`, programs in `/etc/X11/wms`), starts an xterm (not for JWM),
`ttpanel &`, then the manager. `release/stage2.sh` installs the menu files;
`release/permscan.py` is the release gate (no world-writable dirs without
the sticky bit).

## 2. The shape to reach

```
 /etc/X11/apps/*.desktop      the system's entries (packages drop theirs here)
 ~/.apps/*.desktop            the user's own, same form
 mkmenus                      reads both, writes:
   /usr/openwin/lib/openwin-menu-apps     olwm syntax; openwin-menu gains
                                          "Applications" MENU <that file>
   /usr/x11r6/lib/X11/jwm/apps.jwmrc      <Include>d by system.jwmrc
   the apps/more/games blocks of system.twmrc, between marker comments
   (and of ~/.twmrc when it carries the markers)
 ttpanel                      reads the same entries: its defaults, and the
                              dialog's picker; ~/.ttpanelrc stays the order
```

**The entry format** is the xdg `.desktop` subset, so that habits and
other systems' files carry over:

    [Desktop Entry]
    Name=Web browser
    Exec=xmanx
    Icon=paint                 one of the panel's drawn icons
    Categories=Network;        Game → the Games menu, Utility → More,
                               anything else → Applications
    Terminal=true              run in xterm -T Name -e, as Mail, Vim and
                               Nano are today
    X-SP1-Panel=true           a default panel button

`%f %u` and the other field codes are dropped; `NoDisplay=true` hides an
entry; `Name[xx]` variants are ignored (the TT's locale is C).

**Policy and presentation.** The generator knows the three syntaxes and
the quoting of each (`f.exec "exec ... &"`, `<Program label="...">`,
`"Label" exec ...`); the entries know nothing about any window manager.
`/etc/X11/apps` follows `/etc/X11/wm` and `/etc/X11/wms`, which sp1 already
owns; `release/FHS.md` may move it later.

## 3. Steps, in order

1. **`apps.c` + `mkmenus.c`** in `xserver-r6/xdm/`, C89 for the TT's `cc`,
   built beside `ttpanel` in `xserver-r6/build.sh`. The parser is shared
   with the panel. The first check: entries for today's 21 programs
   generate menus that `diff` clean against today's `system.twmrc` and
   `system.jwmrc` blocks, and openwin-menu gains the same list.
2. **Plumbing.** `mkpayload.sh` carries the entries and the program;
   `stage2.sh` installs them and runs `mkmenus` once; `Xsession` runs it
   before the window manager (a handful of small files, cheap on a 68030),
   so a user's `~/.apps` is in the menu at every login. The markers in
   `system.twmrc`, the `<Include>` in `system.jwmrc`, the `MENU` line in
   `openwin-menu`. `permscan.py` passes.
3. **The panel.** Defaults come from entries with `X-SP1-Panel=true`
   (the built-in string stays as the fallback when there are none). The
   Edit/Add dialog gains "In the Applications menu" and "In Games"; a
   checked entry writes `~/.apps/NAME.desktop` and runs `mkmenus`, Remove
   deletes it. One dialog then serves all three window managers.
4. **NetHack registers itself.** asv-games' prototype gains
   `/etc/X11/apps/nethack.desktop` (Name=NetHack, Exec=nethack -x,
   Icon=game, Categories=Game;, X-SP1-Panel=true); the hard-coded default
   goes. ttycity and vtcity get `Terminal=true` entries.
5. **Verify in Hatari**, the way build 36 was (`~/dev/asv-release/probe`,
   xshot): the three managers show the same Applications menu; an entry
   added on the panel appears in olvwm's menu at the next click and in twm
   and JWM after their Restart entries; `~/.twmrc` and `~/.jwmrc` users
   are untouched.
6. **Later.** A fourth writer for CDE (`dtwmrc` menu and a `.dt` actions
   file) when CDE runs on ASV: the server's 1.1 tree carries CDE 2.5.3,
   Motif 2.3.8 and shared X11R6.3 for AMIX, but they install over `/usr`
   and the apkg hook refuses them (4a5b829); that port is its own job.
   A small `in-xterm` wrapper for `Terminal=true` would also shorten the
   Mail/Vim/Nano lines.

## 4. Rules that hold throughout

- C89, the TT's `cc`, no new libraries; nothing a window manager needs is
  taught to the entries.
- The generated menus equal today's before anything is added (step 1).
- The release gate (`permscan.py`) and the card build keep passing; the
  menu files' modes stay 644.
- The panel's `~/.ttpanelrc` keeps its meaning and format.
- That session's rules: branch first for non-trivial work; commit and push
  only when the user asks.

## 5. Questions for the user

- `/etc/X11/apps` for the system's entries, or under `/usr/x11r6/lib/X11`
  with the window managers' files? Recommendation: `/etc/X11/apps`,
  beside `wm` and `wms`.
- Real `.desktop` syntax, or the panel's `Label : icon : command` lines
  with a category added? Recommendation: the `.desktop` subset above.
- Should the panel's dialog also edit the system entries when run as root?
  Recommendation: not at first; packages and root's editor own those.

## 6. Build 37, while here

- Fetch `APKG-0.3.15.pkg` and `APKGENG-1.12.10.pkg` into
  `~/dev/asv-release/dl/apkg/` (paths and MD5 sums from
  `https://pkg.amigaux.org/1.1/catalog`, files under
  `https://pkg.amigaux.org/1.1/pkgs/`): `mkpayload.sh` names them since
  4a5b829 and the directory still holds October's 0.2.3 and 1.12.3.
- NetHack: the card has `m68k-wip` at a0db7a1; the branch was 81 commits
  further on 2026-11-26 (68b6b9f), mostly NetHack-5.0 merges. asv-games'
  `fetch.sh` at the new commit, `nethack-asv.patch` re-applied, `mkpkg.sh`.
- manx: `main` is still a21cf0d, which build 36 used; nothing to do.
