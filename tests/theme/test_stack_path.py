"""tests/theme/stack_path.py, on call graphs made up here in the form GCC writes them (-fcallgraph-info=su).

The check of the grant's stack (check_grant_stack.sh) trusts its numbers, so the sum along the deepest chain,
the pick between branches, the way a recursion and the failure paths of the core are counted, and the refusal of
a name that is not one function each have a test of their own.
"""
import io
import os
import tempfile
import unittest
from contextlib import redirect_stdout

import stack_path


def graph(nodes, edges):
    """The text of a .ci file: nodes as {title: (name, frame or None)}, edges as (from, to) titles."""
    lines = ['graph: { title: "x.cpp"']
    for title, (name, frame) in nodes.items():
        size = f"\\n{frame} bytes (static)" if frame is not None else ""
        lines.append(f'node: {{ title: "{title}" label: "{name}\\nx.cpp:1:1{size}" }}')
    lines.append('node: { title: "__indirect_call" label: "Indirect Call Placeholder" shape : ellipse }')
    for source, target in edges:
        lines.append(f'edge: {{ sourcename: "{source}" targetname: "{target}" label: "x.cpp:2:3" }}')
    lines.append("}")
    return "\n".join(lines) + "\n"


def depths(nodes, edges, roots):
    """{root: (depth, [frames of the chain])} as the tool prints them."""
    with tempfile.TemporaryDirectory() as directory:
        with open(os.path.join(directory, "x.cpp.ci"), "w") as handle:
            handle.write(graph(nodes, edges))
        out = io.StringIO()
        with redirect_stdout(out):
            stack_path.main(["stack_path.py", directory, *roots])
    result, current = {}, None
    for line in out.getvalue().splitlines():
        parts = line.split()
        if parts[0] == "DEPTH":
            current = line.rsplit(" ", 1)[0][len("DEPTH "):]
            result[current] = (int(parts[-1]), [])
        elif parts[0] != "END":
            result[current][1].append(int(parts[0]))
    return result


class DeepestChainTests(unittest.TestCase):
    def test_a_chain_is_the_sum_of_its_frames_in_order(self):
        nodes = {"a": ("void a()", 16), "b": ("void b()", 48), "c": ("void c()", 400)}
        got = depths(nodes, [("a", "b"), ("b", "c")], ["a()"])
        self.assertEqual(got["a()"], (464, [16, 48, 400]))

    def test_the_deeper_branch_is_the_one_counted_not_the_longer_one(self):
        nodes = {"a": ("void a()", 16), "b": ("void b()", 300), "c": ("void c()", 40), "d": ("void d()", 40), "e": ("void e()", 40)}
        # a calls b (300 B, a leaf) and c, which goes on through d and e (120 B): b is deeper
        got = depths(nodes, [("a", "b"), ("a", "c"), ("c", "d"), ("d", "e")], ["a()"])
        self.assertEqual(got["a()"], (316, [16, 300]))

    def test_the_deeper_branch_is_the_one_with_the_larger_sum_not_the_larger_frame(self):
        nodes = {"a": ("void a()", 16), "big": ("void big()", 100), "m1": ("void m1()", 60), "m2": ("void m2()", 60)}
        # one frame of 100 B against two of 60 B each: the chain of two is deeper
        got = depths(nodes, [("a", "big"), ("a", "m1"), ("m1", "m2")], ["a()"])
        self.assertEqual(got["a()"], (136, [16, 60, 60]))

    def test_a_function_called_by_two_branches_counts_once_on_each_chain(self):
        nodes = {"a": ("void a()", 8), "b": ("void b()", 8), "c": ("void c()", 8), "leaf": ("void leaf()", 100)}
        got = depths(nodes, [("a", "b"), ("a", "c"), ("b", "leaf"), ("c", "leaf")], ["a()"])
        self.assertEqual(got["a()"][0], 116)

    def test_a_recursion_is_counted_once_and_the_chain_goes_on_below_it(self):
        nodes = {"a": ("void a()", 10), "p": ("void p()", 20), "q": ("void q()", 30), "end": ("void end()", 100)}
        # p and q call each other (a nested value in a nested value); q calls end
        got = depths(nodes, [("a", "p"), ("p", "q"), ("q", "p"), ("q", "end")], ["a()"])
        self.assertEqual(got["a()"], (160, [10, 50, 100]))

    def test_a_function_that_calls_itself_is_counted_once(self):
        nodes = {"a": ("void a()", 10), "r": ("void r()", 64)}
        got = depths(nodes, [("a", "r"), ("r", "r")], ["a()"])
        self.assertEqual(got["a()"], (74, [10, 64]))

    def test_a_call_through_a_pointer_and_a_function_with_no_frame_add_nothing(self):
        nodes = {"a": ("void a()", 10), "lib": ("int lib()", None), "b": ("void b()", 20)}
        got = depths(nodes, [("a", "__indirect_call"), ("a", "lib"), ("a", "b")], ["a()"])
        self.assertEqual(got["a()"][0], 30)

    def test_the_failure_paths_are_not_a_chain(self):
        # An allocation that fails ends in the crash report and a restart; an assert in its own failure function.
        nodes = {"a": ("void a()", 10), "boom": ("void __unhandled_exception(const char*)", 4000), "assert": ("void __assert_func(const char*)", 4000),
                 "ok": ("void ok()", 32)}
        got = depths(nodes, [("a", "boom"), ("a", "assert"), ("a", "ok")], ["a()"])
        self.assertEqual(got["a()"], (42, [10, 32]))

    def test_each_root_is_answered_on_its_own(self):
        nodes = {"a": ("void a()", 10), "b": ("void b()", 20), "c": ("void c()", 300)}
        got = depths(nodes, [("a", "c"), ("b", "c")], ["a()", "b()"])
        self.assertEqual((got["a()"][0], got["b()"][0]), (310, 320))


class RootTests(unittest.TestCase):
    def run_main(self, nodes, roots):
        with tempfile.TemporaryDirectory() as directory:
            with open(os.path.join(directory, "x.cpp.ci"), "w") as handle:
                handle.write(graph(nodes, []))
            with redirect_stdout(io.StringIO()):
                stack_path.main(["stack_path.py", directory, *roots])

    def test_a_name_that_is_two_functions_is_refused(self):
        nodes = {"a1": ("void run(int)", 10), "a2": ("void run(char)", 20)}
        with self.assertRaises(SystemExit) as raised:
            self.run_main(nodes, ["run("])
        self.assertIn("not one", str(raised.exception))

    def test_a_name_that_is_no_function_with_a_frame_is_refused(self):
        nodes = {"a": ("void a()", None)}
        with self.assertRaises(SystemExit):
            self.run_main(nodes, ["a()"])
        with self.assertRaises(SystemExit):
            self.run_main(nodes, ["nothing()"])

    def test_a_folder_with_no_graph_is_refused(self):
        with tempfile.TemporaryDirectory() as directory, self.assertRaises(SystemExit):
            stack_path.main(["stack_path.py", directory, "a()"])


if __name__ == "__main__":
    unittest.main()
