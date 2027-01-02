# xirc: ircII in a Motif window

xirc is a small IRC window for Atari System V: a list of channels and
private chats on the left, the conversation in the middle with the
channel's topic above it, the people in the channel on the right, and a
line to type in at the bottom. ircII does the IRC itself (the connection,
TLS through Manx's network core, PINGs, CTCP answers); xirc starts it and
shows what it says.

It is linked against the system's own Motif (OSF/Motif 1.1.1, in
`/usr/lib/libXm.so` on every ASV), so it looks like the system's other
Motif programs and needs nothing more than ircII. The patcher's `ircii`
feature installs it in `/opt/ircii/bin` with ircII, puts it on the PATH,
and gives the panel's Internet drawer an "IRC chat" button for it.

## Using it

Start it from the panel, or as `xirc`. Server, Connect... asks for:

- the nickname,
- the server and port (irc.libera.chat, port 6697 with TLS, is filled in),
- TLS on or off (port 6667 is the usual plain port),
- a real name, and channels to join once connected (`#a,#b`).

These are kept in `~/.xircrc`. `xirc NICK [SERVER[:PORT]] [-notls]`
connects at once.

TLS needs Manx's random seed once per user: in a terminal, run
`manxtrust seed` and type random keys until the bar is full. xirc says so
if it is missing. The first TLS connection also builds the certificate
store, a minute on a 68030; a handshake takes 10 to 20 seconds.

The conversation is drawn in colour on black, in the manner of BitchX:
`<nick>` lines, three blue stars before joins, parts and mode changes, a
table of the channel's people on joining, `/wi` answers in a box, and the
colours, bold and underlining others send. Under it is a blue status bar:
time, your nick and modes, the channel and its modes, operator / voice /
other counts, lag, away, and the buffers with something new. Drag over
text to copy it.

What you type goes to the channel or chat on screen. Commands:

| typed | does |
|---|---|
| `/j #channel` (`/join`) | joins it (also Channel, Join...) |
| `/l [why]` (`/part`), `/cycle` | leaves the channel; leaves and rejoins |
| `/m nick text` (`/msg`) | a private message; the chat opens on the left |
| `/q nick` (`/query`) | opens a private chat (or double-click a nick) |
| `/me does something` | an action |
| `/t [text]` (`/topic`) | shows or sets the topic |
| `/wi nick`, `/wii nick`, `/ww nick` | whois, whois with idle time, whowas |
| `/ver nick`, `/ping nick` | CTCP version and ping |
| `/op`, `/dop`, `/v`, `/dv nick...` | operator status and voice, several at once |
| `/k nick [why]`, `/kb nick [why]` | kick; ban and kick |
| `/ban [nick or mask]`, `/unban mask` | ban (mask made from user@host), list or lift bans |
| `/c modes`, `/umode modes` | channel modes; your own modes |
| `/away [why]`, `/back` | away and back |
| `/n`, `/url`, `/sv` | the people table again; web addresses seen; say the version |
| `/set rejoin on` or `off` | rejoin at once after a kick (kept in `~/.xircrc`) |
| `/clear`, `/close` | empties the buffer; leaves and closes it |
| `/bhelp`, `/about` | this list in the window |
| `/quit [message]` | disconnects |

Anything else goes to ircII as typed: `/nick`, `/list`, `/ignore`,
`/notify`, `/help`. Its answers appear in the buffer on screen.

Keys: Tab finishes a nick (again: the next that fits); on an empty line
it writes `/msg` and who wrote to you last. Up and Down bring back earlier
lines. Shift+Up and Shift+Down scroll (the Atari keyboard has no PgUp;
PgUp and PgDn work where they exist). Alt+1 to Alt+9 pick a buffer. A `*`
in front of a buffer means something new is in it, a `!` that it names you
or is a private message.

## How it works

xirc runs `irc -d -b -l SCRIPT NICK SERVER:PORT` on two pipes. The script
(`xirc.irc`, built into the program) makes ircII echo every line from the
server tagged `@XIRC@ `, and turns off ircII's own display of what xirc
shows itself (messages, joins, names, topics). ircII keeps processing the
lines, so it still answers PINGs and keeps its records. xirc reads the
tagged lines as IRC; untagged output (whois, errors, `/help`) is shown as
it is. Text is sent as `/quote PRIVMSG target :text`, cut at 400 bytes,
so it always goes to the buffer on screen whatever ircII thinks the
current channel is.

## Building

    sh build.sh asv     # ./xirc for Atari System V
    sh build.sh host    # ./xirc-host on this machine (Motif 2), to try it out

The `asv` build uses gcc-cross-amix and needs:

- ASV's own X11R4 and Motif 1.1 headers in `ASV_XINC`
  (default `~/opt/asv-motif/include`: an ASV system's `/usr/include/X11`
  and `/home/X-distr/includeXm`);
- `libXm.so`, `libXt.so` and `libX11.so` from an ASV system's `/usr/lib`
  in `ASV_XLIBS` (default `~/opt/asv-motif/lib`), to link against;
- `../xserver-r6/work`, from `../xserver-r6/build.sh`: its shadow sysroot
  and the helper objects for the shared libc.

Nothing from ASV is copied into the program: it is linked dynamically
against the system's libraries. ASV's libXm.so also wants `regcmp` and
`regex` from libgen, which has no shared version; `asvstub.c` supplies
stand-ins (only Motif's file selection box uses them, and xirc has none).

Motif 1.1 traps met on the way: a Form whose children refer to each other
(a label tied to the field that is tied to it) is "circular" and loops;
`XmTextDisableRedisplay` is in the headers but not in ASV's library.
The X11R4 library takes `#rrggbb` in `XParseColor` but not as a colour
*name* in `XAllocNamedColor`. The Atari keyboard has no PgUp or PgDn
(Hatari sends the keypad's brackets for them), hence Shift+Up and
Shift+Down.
