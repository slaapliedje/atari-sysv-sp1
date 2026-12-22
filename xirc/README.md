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

What you type goes to the channel or chat on screen. Commands:

| typed | does |
|---|---|
| `/join #channel` | joins it (also Channel, Join...) |
| `/msg nick text` | a private message; the chat opens on the left |
| `/query nick` | opens a private chat (or double-click a nick) |
| `/me does something` | an action |
| `/part [#channel] [why]` | leaves the channel (Channel, Leave) |
| `/close` | leaves and closes the window's buffer |
| `/topic [text]` | shows or sets the topic |
| `/kick nick [why]`, `/op`, `/deop`, `/voice`, `/devoice` | for channel operators |
| `/clear` | empties the buffer on screen |
| `/quit [message]` | disconnects |

Anything else goes to ircII as typed: `/whois`, `/nick`, `/away`,
`/list`, `/help`. Its answers appear in the buffer on screen. Tab finishes
a nick from the channel; Up and Down bring back earlier lines. A `*` in
front of a buffer means something new is in it, a `!` that it names you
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
