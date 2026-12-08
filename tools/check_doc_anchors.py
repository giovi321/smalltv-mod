#!/usr/bin/env python3
"""CI gate: every #anchor link in the docs points at a heading that exists.

Starlight turns each heading into an id (github-slugger). A link such as
[text](#some-heading), [text](page#some-heading) or [text](/site/page/#some-heading)
whose id does not exist builds without an error and lands at the top of the page.
This script finds those links. It reads the .md and .mdx pages of a folder and
needs no Node and no build. Python standard library only.

  python3 tools/check_doc_anchors.py docs/src/content/docs [--list]

Slug rule: lower case, drop everything that is not a letter, a digit, "_", "-" or
a space, then each space becomes "-". Backticks and link targets are dropped
first. A heading that repeats gets "-1", "-2" and so on. Headings in a code fence
do not count. A link to another page is resolved by the last part of its path
(page, page/, page.md, /site/page/); links with a scheme (https:, mailto:) are
skipped. A page name that exists in two folders matches either page.

Exit 0 when every link resolves, 1 when one does not, 2 when the folder is missing.
"""
import argparse
import os
import re
import sys

PAGE_SUFFIXES = (".md", ".mdx")
HEADING_RE = re.compile(r"^#{1,6}\s+(.*?)\s*#*\s*$")
LINK_RE = re.compile(r"\]\(([^)\s]*)#([^)\s]+)\)")
SCHEME_RE = re.compile(r"[a-z][a-z0-9+.-]*:", re.IGNORECASE)
FENCES = ("```", "~~~")


def slug(text):
    """The id Starlight gives a heading with this text."""
    text = text.replace("`", "")
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = re.sub(r"[^\w\- ]", "", text.strip().lower())
    return text.replace(" ", "-")


def heading_ids(text):
    """The set of heading ids in one page."""
    seen, ids, fence = {}, set(), False
    for line in text.splitlines():
        if line.lstrip().startswith(FENCES):
            fence = not fence
            continue
        if fence:
            continue
        m = HEADING_RE.match(line)
        if m:
            s = slug(m.group(1))
            n = seen.get(s, 0)
            seen[s] = n + 1
            ids.add(s if n == 0 else "%s-%d" % (s, n))
    return ids


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def pages_of(root):
    found = []
    for folder, _dirs, names in os.walk(root):
        for name in names:
            if name.endswith(PAGE_SUFFIXES):
                found.append(os.path.join(folder, name))
    return sorted(found)


def scan(root):
    """Yield (state, page, line number, target, anchor) for every anchor link.

    state is "ok", "bad" (the page exists, the heading does not) or "nopage".
    """
    paths = pages_of(root)
    texts = {p: read(p) for p in paths}
    ids = {p: heading_ids(t) for p, t in texts.items()}
    by_name = {}
    for p in paths:
        by_name.setdefault(os.path.splitext(os.path.basename(p))[0], []).append(p)
    for p in paths:
        rel = os.path.relpath(p, root).replace(os.sep, "/")
        for no, line in enumerate(texts[p].splitlines(), 1):
            for m in LINK_RE.finditer(line):
                target, anchor = m.group(1), m.group(2)
                if SCHEME_RE.match(target):
                    continue
                if target in ("", "."):
                    pages = [p]
                else:
                    name = target.rstrip("/").split("/")[-1]
                    name = re.sub(r"\.mdx?$", "", name)
                    pages = by_name.get(name, [])
                if not pages:
                    state = "nopage"
                elif any(anchor in ids[q] for q in pages):
                    state = "ok"
                else:
                    state = "bad"
                yield state, rel, no, target, anchor


def describe(state, rel, no, target, anchor):
    label = {"ok": "ok ", "bad": "BAD", "nopage": "BAD (no such page)"}[state]
    return "%s %s:%d: %s#%s" % (label, rel, no, target, anchor)


def check(root):
    """Return (number of anchor links, list of lines that describe the bad ones)."""
    total, bad = 0, []
    for result in scan(root):
        total += 1
        if result[0] != "ok":
            bad.append(describe(*result))
    return total, bad


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("docs", help="folder with the .md and .mdx pages")
    ap.add_argument("--list", action="store_true",
                    help="print every link, not only the bad ones")
    a = ap.parse_args(argv)
    if not os.path.isdir(a.docs):
        print("error: %s is not a folder" % a.docs, file=sys.stderr)
        return 2
    total, bad = 0, 0
    for result in scan(a.docs):
        total += 1
        if result[0] != "ok":
            bad += 1
        if a.list or result[0] != "ok":
            print(describe(*result))
    print("%d anchor links, %d not resolved" % (total, bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
