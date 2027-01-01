#!/usr/bin/env python3
"""Put braces around every selection and iteration body (MISRA C:2012 rule 15.6).

The rule is Required: the body of an if, else, for or while shall be a compound
statement. The code of this project was written before the rule was adopted and
does not comply; the new code does.

The script only handles a body that is one statement on one line. Anything else
it leaves alone and reports, so that a human looks at it.

    python3 tools/misra_braces.py FILE...
"""
import re
import sys
from pathlib import Path

CTRL = re.compile(r'^(\s*)(if|for|while)\s*\(.*\)\s*$')
ELSE = re.compile(r'^(\s*)else\s*$')


def transform(text):
    lines = text.split('\n')
    out = []
    skipped = []
    i = 0
    while i < len(lines):
        line = lines[i]
        m = CTRL.match(line) or ELSE.match(line)
        if not m:
            out.append(line)
            i += 1
            continue
        indent = m.group(1)
        # the body is the next line, if it is there and it is a statement
        if i + 1 >= len(lines):
            out.append(line)
            i += 1
            continue
        body = lines[i + 1]
        if not body.strip() or body.strip().startswith('#'):
            out.append(line)
            i += 1
            continue
        body_indent = len(body) - len(body.lstrip())
        if body_indent <= len(indent):
            out.append(line)          # no body on its own line: not ours
            i += 1
            continue
        if not body.rstrip().endswith(';'):
            skipped.append((i + 1, line.strip()))
            out.append(line)
            i += 1
            continue
        out.append(line + ' {')
        out.append(body)
        out.append(indent + '}')
        i += 2
    return '\n'.join(out), skipped


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    for name in argv:
        p = Path(name)
        text = p.read_text(encoding='utf-8')
        new, skipped = transform(text)
        if new != text:
            p.write_text(new, encoding='utf-8')
        for line, what in skipped:
            print('%s:%d: left alone, the body is more than one line: %s' % (name, line, what))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
