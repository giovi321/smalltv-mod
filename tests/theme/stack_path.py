"""The deepest stack along the calls below a function, from GCC's call-graph files.

  python3 tests/theme/stack_path.py <dir> <function> [<function> ...]

<dir> holds the *.ci files that `-fcallgraph-info=su` (with -fstack-usage) writes next to the
objects: GCC 10 and later, any target, so the ESP8266 build (xtensa GCC 10.3) and a host build
(GCC 12, 15) give the same kind of file. <function> is a text of the function's name as GCC prints
it, such as `setLocationConsent()`; it must name one function that has a frame.

For each function the answer is the deepest chain of calls below it: every frame on that chain,
and the running sum, in bytes. Printed as

  DEPTH <function> <bytes>
  <frame> <running sum> <function>        (one line per frame, the root first)
  END <function>

What the sum is, and is not:
  - It is the sum of the frames GCC knows (`-fstack-usage`, "static"). A call through a pointer or a
    virtual function (Source::read, the web server's handler table) has no edge, and a call into a
    library that was not compiled with the flag (libc, the Wi-Fi blobs) has no frame; both count 0.
    They are the same for the routes compared with each other.
  - Recursion (ArduinoJson parsing a value inside a value, the manifest scanner) is counted once:
    the frames of a cycle of functions are added up, each once, and the chain goes on from there.
    The real recursion is as deep as the document is nested, which both routes of a comparison share.
  - A frame is what the function itself needs when it is called. The stack pointer is always
    a little below this sum on the device (return addresses and the call into the handler are inside
    the frames; what the web server and the loop hold below the handler is not in any chain here).
"""
import collections
import glob
import os
import re
import shutil
import subprocess
import sys

NODE = re.compile(r'^node: \{ title: "([^"]+)" label: "([^"]*)"')
EDGE = re.compile(r'^edge: \{ sourcename: "([^"]+)" targetname: "([^"]+)"')
FRAME = re.compile(r'^(\d+) bytes \((\w+)')


def read_graph(directory):
    """(frames, names, edges): by node title, the frame in bytes (None: none known), the function's
    name as GCC prints it, and the titles it calls."""
    frames, names = {}, {}
    edges = collections.defaultdict(set)
    files = sorted(glob.glob(os.path.join(directory, "**", "*.ci"), recursive=True))
    if not files:
        raise SystemExit(f"stack_path: no *.ci file under {directory}")
    for path in files:
        with open(path, errors="replace") as handle:
            for line in handle:
                node = NODE.match(line)
                if node:
                    title, label = node.groups()
                    parts = label.split("\\n")
                    names.setdefault(title, parts[0])
                    for part in parts[1:]:
                        size = FRAME.match(part)
                        if size:
                            frames[title] = int(size.group(1))
                    continue
                edge = EDGE.match(line)
                if edge:
                    edges[edge.group(1)].add(edge.group(2))
    # The failure paths end in a crash report and a restart (an allocation that fails, an assert):
    # no chain goes down them.
    dead = {t for t, name in names.items() if re.search(r"__unhandled_exception|__assert_func|__panic_func|\babort\b|raise_exception", name)}
    for source in list(edges):
        edges[source] -= dead
    return frames, names, edges


def pretty(titles, names):
    """The readable name of each node title, by c++filt where it is installed, else GCC's own label."""
    out = {t: names[t] for t in titles}
    tool = shutil.which("c++filt")
    if tool:
        symbols = {t: re.sub(r"\$(\w+)\$(\d+)$", r".\1.\2", re.sub(r"^[^:]*:(?=_Z)", "", t)) for t in titles}
        text = subprocess.run([tool], input="\n".join(symbols[t] for t in titles) + "\n", capture_output=True, text=True).stdout.splitlines()
        if len(text) == len(titles):
            out = dict(zip(titles, text))
    return {t: re.sub(r"std::__cxx11::basic_string<char, std::char_traits<char>, std::allocator<char> >", "std::string", n) for t, n in out.items()}


def find_root(frames, names, text):
    found = sorted(title for title, name in names.items() if text in name and frames.get(title) is not None)
    if len(found) != 1:
        listing = "".join(f"\n  {names[t]}" for t in found[:8])
        raise SystemExit(f"stack_path: {text!r} names {len(found)} functions with a frame, not one:{listing}")
    return found[0]


def components(root, edges):
    """Tarjan's strongly connected components of what `root` reaches, as a list of lists,
    each in the order they were found (a callee's before its caller's)."""
    index, low, on, stack, out = {}, {}, set(), [], []
    counter = [0]
    # iterative, so a long chain of calls cannot hit Python's recursion limit
    work = [(root, iter(sorted(edges.get(root, ()))))]
    index[root] = low[root] = counter[0]
    counter[0] += 1
    stack.append(root)
    on.add(root)
    while work:
        node, children = work[-1]
        advanced = False
        for child in children:
            if child not in index:
                index[child] = low[child] = counter[0]
                counter[0] += 1
                stack.append(child)
                on.add(child)
                work.append((child, iter(sorted(edges.get(child, ())))))
                advanced = True
                break
            if child in on:
                low[node] = min(low[node], index[child])
        if advanced:
            continue
        work.pop()
        if work:
            parent = work[-1][0]
            low[parent] = min(low[parent], low[node])
        if low[node] == index[node]:
            comp = []
            while True:
                member = stack.pop()
                on.discard(member)
                comp.append(member)
                if member == node:
                    break
            out.append(comp)
    return out


def deepest(root, frames, names, edges):
    """[(frame bytes, [node titles])] from the root down the deepest chain; a component of more
    than one node is a recursion, its frame the sum of its members'."""
    comps = components(root, edges)
    which = {}
    for number, comp in enumerate(comps):
        for member in comp:
            which[member] = number
    weight = [sum(frames.get(m) or 0 for m in comp) for comp in comps]
    below = [0] * len(comps)   # the deepest chain below a component, itself included
    pick = [None] * len(comps)   # the next component of that chain
    for number, comp in enumerate(comps):   # callees come first
        best, chosen = 0, None
        for member in comp:
            for target in edges.get(member, ()):
                other = which.get(target)
                if other is None or other == number:
                    continue
                if below[other] > best or (below[other] == best and chosen is not None and other < chosen):
                    best, chosen = below[other], other
        below[number] = weight[number] + best
        pick[number] = chosen
    chain, number = [], which[root]
    while number is not None:
        chain.append((weight[number], comps[number]))
        number = pick[number]
    return chain


def short(name):
    """A function's name without its arguments and its template text, to read in a table."""
    name = re.sub(r"\[with [^\]]*\]", "", name)
    name = re.sub(r"\(.*", "()", name)
    return name.split(" ")[-1] if " " in name else name


def main(argv):
    if len(argv) < 3:
        raise SystemExit(__doc__)
    frames, names, edges = read_graph(argv[1])
    for text in argv[2:]:
        root = find_root(frames, names, text)
        chain = deepest(root, frames, names, edges)
        shown = pretty([t for _, comp in chain for t in comp], names)
        total = sum(frame for frame, _ in chain)
        print(f"DEPTH {text} {total}")
        running = 0
        for frame, comp in chain:
            running += frame
            label = shown[comp[0]] if len(comp) == 1 else "recursion of " + " <-> ".join(sorted(short(shown[m]) for m in comp))
            print(f"{frame:5d} {running:5d} {label[:150]}")
        print(f"END {text}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
