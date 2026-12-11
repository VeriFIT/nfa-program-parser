"""The translation of Mata Script to .emp (pyinterpret.to_emp)."""

import os
import subprocess
import sys
import unittest

from tests.support import PROGRAMS, SOURCE, Workspace
from pyinterpret.to_emp import translate

# The operations of src/cpp/interpreter/parser.h; any other token is a variable.
EMP_OPERATIONS = {
    "load_automaton",
    "load_automata",
    "load_regex",
    "inter",
    "union",
    "compl",
    "concat",
    "interall",
    "unionall",
    "determinize",
    "minimize",
    "is_empty",
    "incl",
    "words_of_lengths",
    "compose",
    "composeall",
    "image",
    "preimage",
    "domain",
    "range",
    "invert",
    "trim",
}


def normal_form(lines):
    """The statements of an .emp program as parse_program() reads them, with the variables numbered in the order
    they first appear, so that two programs that differ only in their names are equal."""
    names, statements = {}, []
    for line in lines:
        tokens = line.replace('(', ' ').replace(')', ' ').split()
        if not tokens or tokens[0].startswith('#'):
            continue
        statements.append(
            tuple(
                token if token in EMP_OPERATIONS or token == '=' else names.setdefault(token, f"v{len(names)}")
                for token in tokens
            )
        )
    return statements


class TranslatingPrograms(unittest.TestCase):
    def test_programs_translate_to_the_emp_programs(self):
        scripts = sorted(PROGRAMS.glob("*.matasc"))
        self.assertEqual(len(scripts), 21)
        for script in scripts:
            with self.subTest(script=script.name):
                emp = script.with_suffix(".emp").read_text().splitlines()
                self.assertEqual(normal_form(translate(script)), normal_form(emp))

    def test_variables_are_numbered_automata(self):
        self.assertEqual(
            translate(PROGRAMS / "nft-preimage.matasc"),
            ["load_automaton aut1", "load_automaton aut2", "aut3 = (preimage aut1 aut2)", "is_empty aut3"],
        )
        self.assertEqual(
            translate(PROGRAMS / "bool_comb_intersect.matasc"), ["load_automata", "aut0 = (interall)", "is_empty aut0"]
        )


class Translating(unittest.TestCase):
    def setUp(self):
        self.workspace = Workspace()

    def tearDown(self):
        self.workspace.close()

    def translate(self, script):
        return translate(self.workspace.file("script.matasc", script))

    def run_translator(self, script):
        program = self.workspace.file("script.matasc", script)
        return subprocess.run(
            [sys.executable, "-m", "pyinterpret.to_emp", program],
            capture_output=True,
            text=True,
            env={**os.environ, "PYTHONPATH": str(SOURCE)},
        )

    def test_nested_applications_get_variables(self):
        self.assertEqual(
            self.translate(
                "(declare-input a Nfa)(declare-input b Nfa)(declare-input c Nfa)\n"
                '(check "r" (nfa:included? (nfa:union-nondeterministic a b c) (nfa:complement (nfa:minimize a))))'
            ),
            [
                "load_automaton aut1",
                "load_automaton aut2",
                "load_automaton aut3",
                "aut4 = (union aut1 aut2)",
                "aut5 = (union aut4 aut3)",
                "aut6 = (minimize aut1)",
                "aut7 = (compl aut6)",
                "incl aut5 aut7",
            ],
        )

    def test_time_echo_and_options_go_away(self):
        self.assertEqual(
            self.translate(
                '(mata-script "0.1.0")(set-option :time-operations true)(declare-param n Int 2)(declare-input a Nfa)\n'
                '(define d (time (concat "determinize-" (to-string n)) (nfa:determinize a)))\n'
                '(echo (to-string (nfa:number-of-states d)))\n'
                '(let ((e (nfa:language-empty? d))) (check e))\n'
                '(exit)\n'
                '(check (nfa:language-empty? a))'
            ),
            ["load_automaton aut1", "aut2 = (determinize aut1)", "is_empty aut2"],
        )

    def test_projections_are_written_where_an_automaton_is_needed(self):
        self.assertEqual(
            self.translate(
                "(declare-input l Nft)(declare-input t Nft)\n"
                "(define range (nft:project-out t (list 0)))\n"
                "(define unused (nft:project-to t (list 0)))\n"
                "(define r (nft:apply t (nft:to-nfa range)))\n"
                "(check (nft:language-empty? r))\n"
                "(check (nft:language-empty? range))\n"
                "(define inverted (nft:invert-levels t))\n"
                "(check (nft:language-empty? inverted))\n"
                "(check (nft:language-empty? (nft:apply inverted l)))"
            ),
            [
                "load_automaton aut1",
                "load_automaton aut2",
                "aut3 = (range aut2)",
                "aut4 = (image aut3 aut2)",
                "is_empty aut4",
                "is_empty aut3",
                "aut5 = (invert aut2)",
                "is_empty aut5",
                "aut6 = (image aut1 aut5)",
                "is_empty aut6",
            ],
        )

    def test_untranslatable(self):
        for script, message in [
            (
                "(declare-input a Nfa)(check (nfa:equivalent? a a))",
                "'nfa:equivalent?' cannot be translated to .emp at 1:29",
            ),
            ("(declare-input a Nfa)(assert (nfa:language-empty? a))", "'assert' cannot be translated to .emp at 1:22"),
            (
                "(declare-input a Nfa)(check (= 1 1))",
                "a check of anything but an emptiness or an inclusion cannot be translated to .emp at 1:22",
            ),
            (
                "(declare-inputs l (List Nfa))(define r (list:reduce nfa:concatenate l))",
                "list:reduce of 'nfa:concatenate' over declare-inputs cannot be translated to .emp at 1:40",
            ),
            (
                "(declare-inputs l (List Nfa))(define r (nfa:complement (list:reduce nfa:intersection l)))",
                "a second operation over the automata of declare-inputs cannot be translated to .emp at 1:40",
            ),
            (
                "(declare-input a Nfa)(declare-inputs l (List Nfa))",
                "declare-inputs next to other input declarations cannot be translated to .emp at 1:22",
            ),
            (
                "(declare-input t Nft)(define r (nft:project-to t (list 0 1)))",
                "'nft:project-to' to other levels than (list 0) or (list 1) cannot be translated to .emp at 1:32",
            ),
            (
                "(declare-input a Nfa)(define r (nfa:reduce a))",
                "operation 'nfa:reduce' is not supported by this interpreter at 1:33",
            ),
            (
                "(declare-input a Nfa)(check (nfa:language-empty? (nfa:concatenate a 1)))",
                "a value that is not an automaton as an operand cannot be translated to .emp at 1:50",
            ),
        ]:
            with self.subTest(script=script):
                result = self.run_translator(script)
                self.assertEqual((result.returncode, result.stdout, result.stderr), (2, "", f"error: {message}\n"))

    def test_translator_needs_no_library(self):
        result = subprocess.run(
            [
                sys.executable,
                "-c",
                "import sys, pyinterpret.to_emp; "
                "print(sorted(m for m in sys.modules if m.startswith(('libmata', 'FAdo'))))",
            ],
            capture_output=True,
            text=True,
            env={**os.environ, "PYTHONPATH": str(SOURCE)},
        )
        self.assertEqual(result.stdout, "[]\n")


if __name__ == "__main__":
    unittest.main()
