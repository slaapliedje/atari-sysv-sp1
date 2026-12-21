"""tzrules: a time zone as zic source for Atari System V's 1991 zic, whose
own zone files stop at the 1987 rules.  The daylight-time changes are found
by asking the zone itself, year by year, so any zone the computer knows
works: this computer's own (time.localtime, which works on Windows too,
where Python has no zone database) or a named one (zoneinfo).  One "only"
rule per change, from a year back to 2037, where ASV's 32-bit clock ends."""
import calendar, datetime, os, time

MONTHS = "Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec".split()
END_YEAR = 2037


def local_offset(t):
    """this computer's zone: (seconds east of GMT, abbreviation) at time t"""
    lt = time.localtime(t)
    off = getattr(lt, "tm_gmtoff", None)
    if off is None:                       # an old Python: from the two clocks
        off = calendar.timegm(lt) - int(t)
    return off, getattr(lt, "tm_zone", None) or time.tzname[lt.tm_isdst > 0]


def named_offset(name):
    from zoneinfo import ZoneInfo         # raises if the zone is unknown here
    z = ZoneInfo(name)

    def f(t):
        d = datetime.datetime.fromtimestamp(t, z)
        return int(d.utcoffset().total_seconds()), d.tzname()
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
