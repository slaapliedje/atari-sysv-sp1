#!/usr/bin/env python3
"""script.h from xirc.irc: the ircII script as a C string, which xirc
writes out for irc -l"""
import os
here = os.path.dirname(os.path.abspath(__file__))
lines = open(os.path.join(here, "xirc.irc")).read().splitlines()
out = ["/* generated from xirc.irc by mkscript.py: do not edit */", "static const char script_text[] ="]
for l in lines:
    out.append('\t"%s\\n"' % l.replace("\\", "\\\\").replace('"', '\\"'))
out[-1] += ";"
open(os.path.join(here, "script.h"), "w").write("\n".join(out) + "\n")
