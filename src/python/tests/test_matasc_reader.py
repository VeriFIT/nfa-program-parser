import contextlib
import io
import unittest

from pyinterpret.matasc import CORE, SIGNATURES, Atom, Checker, Form, ScriptError, lex, parse

NFA_OPERATIONS = CORE | {"nfa:intersection", "nfa:language-empty?", "nfa:included?", "nfa:complement"}


def check(source, operations=NFA_OPERATIONS):
    with contextlib.redirect_stderr(io.StringIO()) as warnings:
        program = Checker(operations).script(parse(source))
    return program, warnings.getvalue()


def text(node):
    if isinstance(node, Form):
        return "(" + " ".join(text(item) for item in node.items) + ")"
    return str(node.value)


class ReadingErrors(unittest.TestCase):
    def assertFails(self, source, message, line, column):
        with self.assertRaises(ScriptError) as caught:
            parse(source)
        self.assertEqual(
            (caught.exception.message, caught.exception.line, caught.exception.column), (message, line, column)
        )

    def test_unterminated_string(self):
        self.assertFails('(echo "ok")\n(echo "never\n ends)', "unterminated string", 2, 7)

    def test_unexpected_parenthesis(self):
        self.assertFails("(define x 1))", "unexpected ')'", 1, 13)

    def test_unclosed_parenthesis(self):
        self.assertFails("(check\n  (not true)", "unclosed '('", 1, 1)

    def test_unexpected_character(self):
        self.assertFails("(echo {})", "unexpected character '{'", 1, 7)

    def test_invalid_integer(self):
        self.assertFails("(+ 1 12ab)", "invalid integer '12ab'", 1, 6)

    def test_empty_keyword(self):
        self.assertFails("(f : 1)", "expected keyword name", 1, 4)

    def test_message_shows_the_position(self):
        self.assertEqual(str(ScriptError("unexpected ')'", 3, 4)), "unexpected ')' at 3:4")


class Reading(unittest.TestCase):
    def test_tokens(self):
        tokens = lex('#!/usr/bin/env mata\n(nfa:included? a :algorithm "say ""hi""" 42 true none $1) ; note')
        atoms = [(token.kind, token.value) for token in tokens if isinstance(token, Atom)]
        self.assertEqual(
            atoms,
            [
                ("name", "nfa:included?"),
                ("name", "a"),
                ("keyword", "algorithm"),
                ("string", 'say "hi"'),
                ("int", 42),
                ("bool", True),
                ("none", None),
                ("input", "1"),
            ],
        )
        self.assertEqual(tokens[0], ('(', 2, 1))

    def test_backslash_is_plain(self):
        self.assertEqual(lex(r'"a\nb"')[0].value, r"a\nb")

    def test_forms(self):
        forms = parse("(a (b c))\n(d)")
        self.assertEqual([text(form) for form in forms], ["(a (b c))", "(d)"])
        self.assertEqual((forms[1].line, forms[1].column), (2, 1))


class Checking(unittest.TestCase):
    def assertRejected(self, source, message, operations=NFA_OPERATIONS):
        with self.assertRaises(ScriptError) as caught:
            check(source, operations)
        self.assertEqual(str(caught.exception), message)

    def test_threading(self):
        program, _ = check(
            "(declare-input a Nfa)(declare-input b Nfa)"
            "(-> a (nfa:intersection b) nfa:complement nfa:language-empty? (check \"r\"))"
        )
        self.assertEqual(
            text(program[-1][1]), "(check (nfa:language-empty? (nfa:complement (nfa:intersection a b))) r)"
        )

    def test_hint_is_dropped_with_a_warning(self):
        program, warnings = check('(declare-input a Nfa)(check (nfa:included? a a :algorithm "naive"))')
        self.assertEqual(text(program[-1][1]), "(check (nfa:included? a a))")
        self.assertEqual(
            warnings, "warning: the hint :algorithm of 'nfa:included?' is ignored by this interpreter at 1:48\n"
        )

    def test_unsupported_operation(self):
        self.assertRejected(
            "(declare-input a Nfa)\n(define r (nfa:reduce a))",
            "operation 'nfa:reduce' is not supported by this interpreter at 2:12",
        )

    def test_operation_of_the_subset_the_engine_lacks(self):
        self.assertRejected(
            "(declare-input a Nfa)\n(define r (nfa:trim a))",
            "operation 'nfa:trim' is not supported by this interpreter at 2:12",
        )

    def test_unsupported_form(self):
        self.assertRejected("(if true 1 2)", "operation 'if' is not supported by this interpreter at 1:2")

    def test_operation_as_a_value(self):
        self.assertRejected(
            "(declare-inputs l (List Nfa))(define r (list:reduce nfa:minimize l))",
            "operation 'nfa:minimize' is not supported by this interpreter at 1:53",
        )

    def test_unknown_name(self):
        self.assertRejected("(define r (not x))", "unknown name 'x' at 1:16")

    def test_arity(self):
        self.assertRejected(
            "(declare-input a Nfa)(check (nfa:included? a))", "'nfa:included?' takes 2 arguments, not 1 at 1:29"
        )

    def test_function_definition(self):
        self.assertRejected("(define (f x) x)", "function definitions are not supported by this interpreter at 1:1")

    def test_declaration_after_a_form(self):
        self.assertRejected(
            "(echo \"x\")\n(declare-input a Nfa)",
            "declarations must come before every form other than set-option and set-info at 2:1",
        )

    def test_unknown_option(self):
        self.assertRejected(
            "(set-option :produce-witnesses true)",
            "option :produce-witnesses is not supported by this interpreter at 1:1",
        )

    def test_header_must_come_first(self):
        self.assertRejected(
            '(set-option :time-repeat "auto")(mata-script "0.1.0")', "mata-script must be the first form at 1:33"
        )

    def test_redefinition(self):
        self.assertRejected("(define x 1)(define x 2)", "'x' is already defined at 1:21")

    def test_input_sort_the_engine_lacks(self):
        with self.assertRaises(ScriptError) as caught:
            Checker(NFA_OPERATIONS, ("Nfa", "Automaton")).script(parse("(declare-input t Nft)"))
        self.assertEqual(str(caught.exception), "sort 'Nft' is not supported by this interpreter at 1:18")

    def test_every_subset_operation_has_a_signature(self):
        self.assertTrue(CORE < set(SIGNATURES))


if __name__ == "__main__":
    unittest.main()
