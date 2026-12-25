"""clock: ttntp (sp1/tools/ttntp, a static program) and its settings for the guest step"""
import importlib.util, os, shutil

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def run(img, work, log, server="pool.ntp.org", chip="tos", zone="auto",
        ttntp="~/dev/asv/sp1/tools/ttntp/ttntp"):
    src = os.path.expanduser(ttntp)
    if not os.path.isfile(src):
        raise SystemExit("clock: %s not built (see sp1/tools/ttntp/README.md)" % src)
    for v, name in ((server, "server"), (zone, "zone")):
        if any(c in str(v) for c in " \t\n'\"`$\\;&|<>"):
            raise SystemExit("clock: %s %r has a character the shell would act on" % (name, v))
    if str(chip) not in ("tos", "gmt"):
        raise SystemExit("clock: chip is tos or gmt, not %r" % chip)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    shutil.copy(src, os.path.join(pay, "ttntp"))
    for f in ("S99ttntp",):
        shutil.copy(os.path.join(SP1, "tools", "ttntp", f), os.path.join(pay, f))
    # the zone's rule for every year up to 2037, written out in TZ itself:
    # this computer's (auto), a US one, or a named one this computer's
    # Python knows. Only a zone whose changes TZ can't say gets a zone file
    # (TZ=:Name), which ASV's libc reads again for every date it converts.
    if zone == "GMT":
        zone = "GMT0"
    elif zone not in ("keep", ""):
        spec = importlib.util.spec_from_file_location(
            "tzrules", os.path.join(os.path.dirname(os.path.abspath(__file__)), "tzrules.py"))
        tz = importlib.util.module_from_spec(spec); spec.loader.exec_module(tz)
        if zone == "auto":
            name, offset = tz.host_zone_name() or "Local", tz.local_offset
        elif zone in tz.US:
            name, offset = zone, tz.US[zone]
        else:
            name = zone
            try:
                offset = tz.named_offset(zone)
            except Exception as e:
                raise SystemExit("clock: this computer does not know the zone %r (%s); "
                                 "zone=auto takes this computer's own" % (zone, e))
        years = tz.tz_years(offset)
        if years:
            with open(os.path.join(pay, "tzyears"), "w", newline="\n") as f:
                f.write("# %s, made by the ASV patcher: the year and its TZ\n" % name)
                f.writelines("%d %s\n" % y for y in years)
            log("clock: zone %s, %s this year, its rules made here up to %d" % (name, years[1][1], tz.END_YEAR))
        else:
            zsrc, std, abbrs = tz.zic_source(name, offset)
            with open(os.path.join(pay, "local.zic"), "w", newline="\n") as f:
                f.write(zsrc)
            log("clock: zone %s (%s, GMT%s) as a zone file up to %d: its changes do not fit "
                "in TZ, so listing files with dates will be slow" % (name, "/".join(abbrs), tz.hm(std) if std else "", tz.END_YEAR))
        zone = name
    with open(os.path.join(pay, "settings"), "w", newline="\n") as f:
        f.write("SERVER='%s'\nCHIP=%s\nZONE='%s'\n" % (server, chip, zone))
    log("clock: ttntp (%d bytes), server %s, chip %s, zone %s"
        % (os.path.getsize(src), server or "(none)", chip, zone))
