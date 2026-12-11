"""Mata Script on the NFA engines, run as `python -m pyinterpret.interpret <Engine> script.matasc …`."""

import re
import unittest

from tests.support import Workspace, available, records

# a b*
AB = """@NFA-explicit
%Alphabet-auto
%Initial q0
%Final q1
q0 a q1
q1 b q1
"""
# (a|b)*
UNIVERSAL = """@NFA-explicit
%Alphabet-auto
%Initial q0
%Final q0
q0 a q0
q0 b q0
"""
# The empty language.
EMPTY = """@NFA-explicit
%Alphabet-auto
%Initial q0
%Final q1
q0 a q0
"""
HEADER = '(mata-script "0.1.0" :profile core)\n'
LOADER = {"construction", "conversion"}
SECONDS = re.compile(r"\d+(\.\d+)?(e-?\d+)?$")


class NfaScripts:
    """Every test, run on the engine of the subclass."""

    engine = None

    def setUp(self):
        self.workspace = Workspace()
        self.ab = self.workspace.file("ab.mata", AB)
        self.universal = self.workspace.file("universal.mata", UNIVERSAL)
        self.empty = self.workspace.file("empty.mata", EMPTY)

    def tearDown(self):
        self.workspace.close()

    def run_script(self, script, *arguments, status=0):
        result = self.workspace.run(self.engine, HEADER + script, *arguments)
        self.assertEqual(result.returncode, status, result.stderr)
        return result

    def checks(self, script, *arguments):
        """The records of script on the inputs ab, universal and empty, without the loader's."""
        result = self.run_script(
            "(declare-input ab Nfa)(declare-input universal Nfa)(declare-input empty Nfa)\n" + script,
            self.ab,
            self.universal,
            self.empty,
            *arguments,
        )
        labelled, other = records(result.stdout)
        self.assertEqual(other, [])
        self.assertTrue(LOADER <= labelled.keys(), result.stdout)
        return {label: value for label, value in labelled.items() if label not in LOADER}

    def test_every_operation(self):
        self.assertEqual(
            self.checks("""
            (check "inter" (nfa:language-empty? (nfa:intersection ab universal)))
            (check "inter-empty" (nfa:language-empty? (nfa:intersection ab empty)))
            (check "inter-3" (nfa:language-empty? (nfa:intersection ab universal empty)))
            (check "union" (nfa:language-empty? (nfa:union-nondeterministic empty ab)))
            (check "union-empty" (nfa:language-empty? (nfa:union-nondeterministic empty empty)))
            (check "concat" (nfa:language-empty? (nfa:concatenate ab universal)))
            (check "concat-empty" (nfa:language-empty? (nfa:concatenate ab empty)))
            (check "complement" (nfa:language-empty? (nfa:complement ab)))
            (check "complement-universal" (nfa:language-empty? (nfa:complement universal)))
            (check "minimal" (nfa:equivalent? ab (nfa:minimize (nfa:determinize ab))))
            (check "included" (nfa:included? ab universal))
            (check "not-included" (nfa:included? universal ab))
            (check "equivalent" (nfa:equivalent? ab universal))
            (check "reduce" (nfa:language-empty? (list:reduce nfa:intersection (list ab universal empty))))
            """),
            {
                "inter": "false",
                "inter-empty": "true",
                "inter-3": "true",
                "union": "false",
                "union-empty": "true",
                "concat": "false",
                "concat-empty": "true",
                "complement": "false",
                "complement-universal": "true",
                "minimal": "true",
                "included": "true",
                "not-included": "false",
                "equivalent": "false",
                "reduce": "true",
            },
        )

    def test_core_functions(self):
        result = self.run_script("""
            (define numbers (list 1 2 3))
            (echo (to-string (list:take numbers 2)))
            (echo (to-string (list:drop numbers 2)))
            (echo (to-string (list:nth numbers 1)))
            (echo (to-string (list:length numbers)))
            (echo (to-string (list:reduce + numbers)))
            (echo (concat "a" "b" (to-string (- 1 3)) (to-string (< 1 2)) (to-string (not (= "x" "y")))))
            (let ((x 1) (y (+ x 1))) (echo (to-string (list x y))))
            (check (= (list 1 (list 2)) (list 1 (list 2))))
            (check "-> threads" (-> 1 (+ 2) (= 3)))
            (exit)
            (echo "after exit")
            """)
        self.assertEqual(
            result.stdout.splitlines(),
            ["(1 2)", "(3)", "2", "3", "6", "ab-2truetrue", "(1 2)", "true", "-> threads: true"],
        )

    def test_engine_output_is_suppressed(self):
        # The engines print a record of their own for every call ('intersection: …', 'emptiness_check: …').
        self.assertEqual(self.checks('(check "r" (nfa:language-empty? (nfa:intersection ab ab)))'), {"r": "false"})

    def test_time_once(self):
        found = self.checks('(define r (time "operation" (nfa:intersection ab universal)))')
        self.assertRegex(found["operation"], SECONDS)
        self.assertEqual(found.keys(), {"operation"})

    def test_time_auto_prints_the_output_of_the_first_evaluation_only(self):
        result = self.run_script(
            """
            (set-option :time-repeat "auto")
            (set-option :time-operations true)
            (declare-input ab Nfa)
            (define r (time "operation" (echo "inside") (check "result" (nfa:language-empty? ab))
                                        (time "inner" (nfa:intersection ab ab))))
            """,
            self.ab,
        )
        lines = result.stdout.splitlines()
        self.assertEqual(
            [line.partition(": ")[0] for line in lines],
            [
                "construction",
                "conversion",
                "inside",
                "nfa:language-empty?",
                "result",
                "nfa:intersection",
                "inner",
                "operation",
            ],
        )
        self.assertEqual(lines[4], "result: false")
        self.assertRegex(lines[-1].partition(": ")[2], SECONDS)

    def test_time_operations_number_repeated_records(self):
        found = self.checks("""
            (set-option :time-operations true)
            (define x (nfa:intersection ab universal empty))
            (define y (nfa:complement ab))
            """)
        self.assertEqual(sorted(found), ["nfa:complement", "nfa:intersection", "nfa:intersection#2"])

    def test_repeated_label(self):
        result = self.run_script('(check "r" true)\n(check "r" false)', status=2)
        self.assertEqual(result.stdout, "r: true\n")
        self.assertIn("the record label 'r' is already printed", result.stderr)
        self.assertIn("at 3:1", result.stderr)

    def test_failed_assertion(self):
        result = self.run_script('(assert (= 1 2))\n(echo "goes on")', status=1)
        self.assertEqual(result.stdout, "goes on\n")
        self.assertEqual(result.stderr, "assertion failed at 2:1\n")

    def test_parameters(self):
        script = '(declare-param n Int 2)(declare-param name String)(echo (concat name (to-string (+ n 1))))'
        self.assertEqual(self.run_script(script, "--param=name=x").stdout, "x3\n")
        self.assertEqual(self.run_script(script, "--param=n=5", "--param=name=a=b").stdout, "a=b6\n")
        self.assertIn("no value for parameter 'name'", self.run_script(script, status=2).stderr)
        self.assertIn(
            "'five' is not an Int", self.run_script(script, "--param=n=five", "--param=name=x", status=2).stderr
        )
        self.assertIn(
            "--param m: the script declares no such parameter", self.run_script(script, "--param=m=1", status=2).stderr
        )
        self.assertIn("unknown option --jump=no-jump", self.run_script(script, "--jump=no-jump", status=2).stderr)

    def test_inputs(self):
        both = self.workspace.file("both.mata", AB + UNIVERSAL)
        found = self.run_script(
            "(declare-input ab Nfa)(declare-input universal Nfa)(check \"included\" (nfa:included? ab universal))", both
        )
        self.assertIn("included: true", found.stdout.splitlines())
        found = self.run_script(
            "(declare-input first Nfa)(declare-inputs rest (List Automaton))(echo (to-string (list:length rest)))",
            self.ab,
            both,
            self.empty,
        )
        self.assertEqual(found.stdout.splitlines()[-1], "3")
        self.assertIn(
            "1 of the 2 automata of the inputs are not taken by a declaration",
            self.run_script("(declare-input ab Nfa)", self.ab, self.ab, status=2).stderr,
        )
        self.assertIn(
            "no input for 'b'", self.run_script("(declare-input a Nfa)(declare-input b Nfa)", self.ab, status=2).stderr
        )
        self.assertIn("the script declares no inputs", self.run_script("(echo \"x\")", self.ab, status=2).stderr)

    def test_unsupported_operations_are_rejected_before_loading(self):
        for script, message in [
            ("(declare-input t Nft)", "sort 'Nft' is not supported by this interpreter at 2:18"),
            (
                "(declare-input a Nfa)(define r (nft:compose a a))",
                "operation 'nft:compose' is not supported by this interpreter at 2:33",
            ),
            (
                "(declare-input a Nfa)(echo (to-string (nfa:number-of-states a)))",
                "operation 'nfa:number-of-states' is not supported by this interpreter at 2:40",
            ),
            ("(declare-input a Nfa)(print a)", "operation 'print' is not supported by this interpreter at 2:23"),
        ]:
            result = self.run_script(script, self.ab, status=2)
            self.assertEqual((result.stdout, result.stderr), ("", f"error: {message}\n"))

    def test_library_error(self):
        result = self.run_script(
            "(declare-input a Nfa)(check (nfa:language-empty? a))", str(self.workspace.path / "missing.mata"), status=2
        )
        self.assertIn("missing.mata", result.stderr)


@unittest.skipUnless(available("libmata"), "mata's Python bindings are not installed")
class MataEngineScripts(NfaScripts, unittest.TestCase):
    engine = "MataEngine"


@unittest.skipUnless(available("libmata") and available("FAdo"), "FAdo or mata's bindings are not installed")
class FadoEngineScripts(NfaScripts, unittest.TestCase):
    engine = "FadoEngine"


if __name__ == "__main__":
    unittest.main()
