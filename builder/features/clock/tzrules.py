"""tzrules: a time zone as zic source for Atari System V's 1991 zic, whose
own zone files stop at the 1987 rules.  The daylight-time changes are found
by asking the zone itself, year by year, so any zone the computer knows
works: this computer's own (time.localtime, which works on Windows too,
where Python has no zone database) or a named one (zoneinfo).  One "only"
rule per change, from a year back to 2037, where ASV's 32-bit clock ends."""
import calendar, datetime, os, time

MONTHS = "Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec".split()
END_YEAR = 2037


# Windows names a zone "Mountain Standard Time", in its own language and with
# spaces; zic wants a word. By the zone's key in the registry, which is
# English everywhere: (standard, daylight)
WINDOWS = {}
for _abbr, _keys in {
    "HST": "Hawaiian", "AKST AKDT": "Alaskan", "PST PDT": "Pacific;Pacific Standard Time (Mexico)",
    "MST MDT": "Mountain;US Mountain;Mountain Standard Time (Mexico)",
    "CST CDT": "Central;Canada Central;Central Standard Time (Mexico);Central America",
    "EST EDT": "Eastern;US Eastern;SA Pacific;Eastern Standard Time (Mexico);Haiti;Cuba",
    "AST ADT": "Atlantic", "NST NDT": "Newfoundland",
    "GMT BST": "GMT", "GMT": "Greenwich", "UTC": "UTC",
    "CET CEST": "W. Europe;Central Europe;Romance;Central European",
    "EET EEST": "E. Europe;FLE;GTB;Middle East;Egypt;Kaliningrad",
    "MSK": "Russian", "SAST": "South Africa", "IST IDT": "Israel", "IST": "India",
    "PKT": "Pakistan", "ICT": "SE Asia", "SGT": "Singapore", "CST": "China;Taipei",
    "JST": "Tokyo", "KST": "Korea", "AWST": "W. Australia", "ACST ACDT": "Cen. Australia;AUS Central",
    "AEST AEDT": "AUS Eastern;Tasmania;E. Australia", "NZST NZDT": "New Zealand",
}.items():
    for _k in _keys.split(";"):
        WINDOWS[_k if "Time" in _k or _k == "UTC" else _k + " Standard Time"] = (_abbr.split() * 2)[:2]


def windows_key():
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                            r"SYSTEM\CurrentControlSet\Control\TimeZoneInformation") as k:
            return winreg.QueryValueEx(k, "TimeZoneKeyName")[0].split("\0")[0]
    except (ImportError, OSError):
        return None


def abbreviation(name, dst, key=None):
    """NAME if zic can take it, else the zone's usual abbreviation, else LST or
    LDT (local standard, local daylight time)"""
    if 3 <= len(name) <= 6 and name.isascii() and name.isalpha():
        return name
    pair = WINDOWS.get(key) or WINDOWS.get(name) or \
        WINDOWS.get(name.replace(" Daylight ", " Standard ").replace(" Summer ", " Standard "))
    return (pair or ("LST", "LDT"))[1 if dst else 0]


_key = [False]


def local_offset(t):
    """this computer's zone: (seconds east of GMT, abbreviation) at time t"""
    lt = time.localtime(t)
    off = getattr(lt, "tm_gmtoff", None)
    if off is None:                       # an old Python: from the two clocks
        off = calendar.timegm(lt) - int(t)
    if _key[0] is False:
        _key[0] = windows_key()
    return off, abbreviation(getattr(lt, "tm_zone", None) or time.tzname[lt.tm_isdst > 0],
                             lt.tm_isdst > 0, _key[0])


def named_offset(name):
    from zoneinfo import ZoneInfo         # raises if the zone is unknown here
    z = ZoneInfo(name)

    def f(t):
        d = datetime.datetime.fromtimestamp(t, z)
        return int(d.utcoffset().total_seconds()), abbreviation(d.tzname(), bool(d.dst()))
    return f


def host_zone_name():
    """the IANA name of this computer's zone where it can be told, else None"""
    tz = os.environ.get("TZ", "").lstrip(":")
    if "/" in tz and not tz.startswith("/"):
        return tz
    try:
        link = os.path.realpath("/etc/localtime")
        if "zoneinfo/" in link:
            return link.split("zoneinfo/", 1)[1]
    except OSError:
        pass
    return None


def transitions(offset, y0, y1):
    """(time of change, offset before, after, abbreviation after) for every
    change in [y0, y1]: an hourly scan, then down to the second"""
    out = []
    t = calendar.timegm((y0, 1, 1, 0, 0, 0))
    end = calendar.timegm((y1 + 1, 1, 1, 0, 0, 0))
    prev = offset(t)
    while t < end:
        n = t + 3600
        cur = offset(n)
        if cur[0] != prev[0]:
            lo, hi = t, n                 # prev at lo, cur at hi
            while hi - lo > 1:
                mid = (lo + hi) // 2
                if offset(mid)[0] == prev[0]:
                    lo = mid
                else:
                    hi = mid
            out.append((hi, prev[0], cur[0], cur[1]))
        prev = cur
        t = n
    return out


def hm(s):
    sign = "-" if s < 0 else ""
    s = abs(s)
    return "%s%d:%02d" % (sign, s // 3600, s // 60 % 60)


def zic_source(name, offset, y0=None):
    """zic source for zone NAME, its changes from y0 (last year) to 2037;
    returns (text, standard offset, list of abbreviations)"""
    y0 = y0 or time.gmtime().tm_year - 1
    ch = transitions(offset, y0, END_YEAR)
    jan = offset(calendar.timegm((y0 + 1, 1, 15, 12, 0, 0)))
    jul = offset(calendar.timegm((y0 + 1, 7, 15, 12, 0, 0)))
    std = min(jan, jul, key=lambda x: x[0])           # the smaller offset is standard
    lines = ["# %s for Atari System V's zic, made by the ASV patcher from this" % name,
             "# computer's own zone: every change from %d to %d." % (y0, END_YEAR), ""]
    if not ch:
        lines.append("Zone\t%s\t%s\t-\t%s" % (name, hm(std[0]), std[1]))
        return "\n".join(lines) + "\n", std[0], [std[1]]
    rule = "SP1"
    abbrs = set()
    for when, before, after, abbr in ch:
        wall = time.gmtime(when + before)              # zic's AT: wall clock before the change
        save = after - std[0]
        at = "%d:%02d" % (wall.tm_hour, wall.tm_min)
        if wall.tm_sec:
            at += ":%02d" % wall.tm_sec
        lines.append("Rule\t%s\t%d\tonly\t-\t%s\t%d\t%s\t%s\t%s" % (
            rule, wall.tm_year, MONTHS[wall.tm_mon - 1], wall.tm_mday,
            at, hm(save) if save else "0", abbr))
        abbrs.add(abbr)
    lines += ["", "Zone\t%s\t%s\t%s\t%%s" % (name, hm(std[0]), rule)]
    return "\n".join(lines) + "\n", std[0], sorted(abbrs | {std[1]})


def us_offset(std, names):
    """one of the four US zones by today's rule (second Sunday in March to the
    first in November, at 2:00), for a computer without a zone database"""
    def sunday(y, m, n):
        d = datetime.date(y, m, 1)
        return calendar.timegm((y, m, 1 + (6 - d.weekday()) % 7 + 7 * (n - 1), 2, 0, 0))

    def f(t):
        y = time.gmtime(t + std).tm_year
        dst = sunday(y, 3, 2) - std <= t < sunday(y, 11, 1) - std - 3600
        return (std + 3600, names[1]) if dst else (std, names[0])
    return f


US = {"US/Eastern": us_offset(-18000, ("EST", "EDT")), "US/Central": us_offset(-21600, ("CST", "CDT")),
      "US/Mountain": us_offset(-25200, ("MST", "MDT")), "US/Pacific": us_offset(-28800, ("PST", "PDT"))}


def tz_years(offset, y0=None):
    """[(year, TZ value)] from last year to 2037, the rule written out in TZ
    itself: MST7:00:00MDT6:00:00;67/2:00:00,305/2:00:00 (System V's own form,
    days counted from 1).  With TZ=:Zone/Name ASV's libc reads the zone file again for
    every date it converts, which makes ls -l six times slower.  The offsets
    have seconds because init, which cuts the value at the ";", doubles the
    character before it: 6:00:000 still reads as six hours.  None if a year
    has changes this form can't say."""
    y0 = y0 or time.gmtime().tm_year - 1
    ch = transitions(offset, y0, END_YEAR)
    out = []
    for y in range(y0, END_YEAR + 1):
        mine = [c for c in ch if time.gmtime(c[0] + c[1]).tm_year == y]
        if not mine:
            o = offset(calendar.timegm((y, 7, 1, 0, 0, 0)))
            out.append((y, "%s%s:00" % (o[1], hm(-o[0]))))
            continue
        if len(mine) != 2 or mine[0][1] != mine[1][2] or mine[0][2] != mine[1][1]:
            return None
        start, end = sorted(mine, key=lambda c: c[1])      # daylight time starts from the smaller offset

        def at(c):
            w = time.gmtime(c[0] + c[1])                   # wall clock before the change
            return "%d/%d:%02d:%02d" % (w.tm_yday, w.tm_hour, w.tm_min, w.tm_sec)
        out.append((y, "%s%s:00%s%s:00;%s,%s" % (end[3], hm(-start[1]), start[3], hm(-start[2]), at(start), at(end))))
    return out
