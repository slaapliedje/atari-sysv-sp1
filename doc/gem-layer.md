# GEM programs on Atari System V (patcher 1.7)

The second step of the GEM layer. `tosrun` (the first, patcher 1.6) runs a
TOS program as a Unix process and answers its GEMDOS, BIOS and XBIOS calls;
here it answers `trap #2` too, the AES and the VDI, through X.

**Decided 2026-12-22: every GEM window is an X window of its own**, among the
Unix ones, not one X window holding a GEM screen. It is the nearest thing to
MultiTOS, where the windows of all programs share the one screen and the
system moves and stacks them: here X is that screen and the window manager
does the moving and stacking.

First target: AtariWorks 1.207 (a user's own copy; nothing of it is in this
repository). Runs without GDOS, uses no Line-A calls.

## What it asks for

Logged under TT TOS 3.06 in Hatari: start, new word processor document,
typing, the File menu. 32 AES calls, 26 VDI calls.

- AES: appl_init/exit, evnt_multi, graf_mouse/handle/mkstate/growbox,
  rsrc_load/free/gaddr/obfix, menu_bar/icheck/ienable/text,
  objc_draw/change/offset, form_alert/do/dial/center,
  wind_create/open/delete/get/set/find/update, scrp_read/write,
  shel_read/envrn
- VDI: v_opnvwk, vq_extnd, vs_clip, vswr_mode, v_pline, v_gtext, v_bar,
  vro_cpyfm, vrt_cpyfm, vsl_*, vsf_*, vst_*, vqt_width/name/fontinfo
- Super(0) and back once at the start, which tosrun refuses today
- 383 of its 385 drawing calls run inside a vs_clip rectangle

## How it fits together

- **One set of screen coordinates.** The program sees a GEM screen (X, Y from
  0,0; the size of the X screen below the menu). A GEM window's work area is
  the X window's inside, at the same place, so mouse and drawing coordinates
  need only an offset.
- **Which X window a drawing call is for.** The window whose work area holds
  the clip rectangle; with several overlapping, the one the program last
  asked the rectangle list of (wind_get WF_FIRSTXYWH/NEXTXYWH), else the top
  one. Drawing with no clip, or outside every window, goes to the dialog on
  show, else nowhere.
- **Contents are kept.** Each window has a pixmap the drawing goes to, copied
  to the window. An exposure in X is answered from it and the program is not
  asked; WM_REDRAW is sent only when a window opens or grows.
  wind_get's rectangle list is always the whole work area.
- **Window manager.** Its title bar, closer and size box stand for GEM's:
  WM_DELETE_WINDOW -> WM_CLOSED, a move -> WM_MOVED, a resize -> WM_SIZED, focus ->
  WM_TOPPED. GEM's scroll bars, arrows and info line are drawn by us, inside
  the X window and outside the work area.
- **Menu bar.** At the top of each of the program's windows, inside it, as
  in other X programs; in a small window of its own while none is open. (A
  bar of its own along the screen, tried first, lay on top of the documents
  as soon as there was a window manager.) Drop-downs are override-redirect
  windows.
- **Dialogs.** form_dial(FMD_START) opens a transient window the size it
  names; objc_draw into it goes there.
- **Drawing.** Text in the system font with X's own text and bitmap calls
  where the result is the same; resource objects (boxes, buttons, icons) by code
  taken from EmuTOS (GPL 2, as sp1 is).
- **Events.** evnt_multi waits in select() on the X connection with the timer;
  the TT's scan codes come from the X key codes.

## Order of work

1. trap #2, appl_init, the X connection, resources; the GDOS warning
   (form_alert) in an X window, answered with the mouse.
2. The menu bar and AtariWorks' opening dialog (form_do).
3. A document window: drawing, typing, closing.
4. Scrolling, sizing, a second document, the file selector, cut and paste.
5. A second program at once; other GEM programs.

Each step is compared with a picture of the same screen under TOS.
