"""Mata Script on the transducer engine FadoNftEngine."""

import unittest

from tests.support import Workspace, available, records


def nft(transitions, final="q2", extra_levels=""):
    """A transducer of two levels over the symbols 97 (a) and 98 (b); q1 is on level 1."""
    return (
        f"@NFT-explicit\n%Alphabet-auto\n%Initial q0\n%Final {final}\n%Levels q0:0 q1:1 q2:0{extra_levels}\n"
        f"%LevelsNum 2\n{transitions}"
    )


# a+ to b+, letter by letter.
A_TO_B = nft("q0 97 q1\nq1 98 q2\nq2 97 q1\n")
# The identities on a+ and on b+.
A_WORDS = nft("q0 97 q1\nq1 97 q2\nq2 97 q1\n")
B_WORDS = nft("q0 98 q1\nq1 98 q2\nq2 98 q1\n")
# A_TO_B with a state on no accepting run.
A_TO_B_USELESS = nft("q0 97 q1\nq1 98 q2\nq2 97 q1\nq0 98 q3\n", extra_levels=" q3:0")
# No accepted pair.
NOTHING = nft("q0 97 q1\nq1 98 q0\n")


@unittest.skipUnless(available("libmata") and available("FAdo"), "FAdo or mata's bindings are not installed")
class FadoNftScripts(unittest.TestCase):
    def setUp(self):
        self.workspace = Workspace()
        self.inputs = [
            self.workspace.file(f"{name}.mata", text)
            for name, text in [
                ("a_to_b", A_TO_B),
                ("a_words", A_WORDS),
                ("b_words", B_WORDS),
                ("useless", A_TO_B_USELESS),
                ("nothing", NOTHING),
            ]
        ]

    def tearDown(self):
        self.workspace.close()

    def run_script(self, script, status=0):
        result = self.workspace.run(
            "FadoNftEngine",
            '(mata-script "0.1.0" :requires (transducers))\n'
            "(declare-input t Nft)(declare-input a Nft)(declare-input b Nft)"
            "(declare-input useless Nft)(declare-input nothing Nft)\n" + script,
            *self.inputs,
        )
        self.assertEqual(result.returncode, status, result.stderr)
        return result

    def test_every_operation(self):
        labelled, other = records(
            self.run_script("""
            (define a-words (nft:to-nfa (nft:project-to a (list 0))))
            (define b-words (nft:to-nfa (nft:project-to b (list 0))))
            (check "compose" (nft:language-empty? (nft:compose t (nft:invert-levels t))))
            (check "compose-mismatch" (nft:language-empty? (nft:compose t t)))
            (check "compose-3" (nft:language-empty? (nft:compose t (nft:invert-levels t) t)))
            (check "image" (nfa:language-empty? (nft:apply t a-words)))
            (check "image-mismatch" (nfa:language-empty? (nft:apply t b-words)))
            (check "preimage" (nfa:language-empty? (nft:apply (nft:invert-levels t) b-words)))
            (check "preimage-mismatch" (nfa:language-empty? (nft:apply (nft:invert-levels t) a-words)))
            (check "domain" (nfa:language-empty? (nft:apply t (nft:project-to t (list 0)))))
            (check "range" (nfa:language-empty? (nft:apply t (nft:project-to t (list 1)))))
            (check "out-range" (nfa:language-empty? (nft:apply t (nft:project-out t (list 1)))))
            (check "out-domain" (nfa:language-empty? (nft:apply t (nft:project-out t (list 0)))))
            (check "union" (nft:language-empty? (nft:union-nondeterministic nothing t)))
            (check "union-nothing" (nft:language-empty? (nft:union-nondeterministic nothing (nft:trim nothing))))
            (check "concat" (nft:language-empty? (nft:concatenate t a)))
            (check "concat-nothing" (nft:language-empty? (nft:concatenate t nothing)))
            (check "nfa-union" (nfa:language-empty? (nfa:union-nondeterministic a-words b-words)))
            (check "nfa-concat" (nfa:language-empty? (nfa:concatenate a-words b-words)))
            (check "trim" (< (nft:number-of-states (nft:trim useless)) (nft:number-of-states useless)))
            (check "nfa-trim" (= (nfa:number-of-states (nfa:trim a-words)) (nfa:number-of-states a-words)))
            (echo (concat "states: " (to-string (nft:number-of-states useless))))
            (echo (concat "transitions: " (to-string (nft:number-of-transitions useless))))
            (echo (concat "nfa-transitions: " (to-string (nfa:number-of-transitions a-words))))
            """).stdout
        )
        # The loader prints a 'construction' record per transducer.
        self.assertEqual([line for line in other if not line.startswith("construction: ")], [])
        self.assertTrue({"mataparsing", "pairconversion", "construction"} <= labelled.keys())
        for label in ("mataparsing", "pairconversion", "construction"):
            del labelled[label]
        self.assertEqual(
            labelled,
            {
                "compose": "false",
                "compose-mismatch": "true",
                "compose-3": "false",
                "image": "false",
                "image-mismatch": "true",
                "preimage": "false",
                "preimage-mismatch": "true",
                "domain": "false",
                "range": "true",
                "out-range": "false",
                "out-domain": "true",
                "union": "false",
                "union-nothing": "true",
                "concat": "false",
                "concat-nothing": "true",
                "nfa-union": "false",
                "nfa-concat": "false",
                "trim": "true",
                "nfa-trim": "true",
                "states": "3",
                "transitions": "3",
                "nfa-transitions": labelled["nfa-transitions"],
            },
        )
        self.assertGreater(int(labelled["nfa-transitions"]), 0)

    def test_projection_to_other_levels(self):
        result = self.run_script("(define r (nft:project-to t (list 0 1)))", status=2)
        self.assertIn(
            "'nft:project-to' of a transducer of two levels takes (list 0) or (list 1) at 3:11", result.stderr
        )

    def test_unsupported_operation(self):
        result = self.run_script("(define r (nfa:intersection a b))", status=2)
        self.assertEqual(
            (result.stdout, result.stderr),
            ("", "error: operation 'nfa:intersection' is not supported by this interpreter at 3:12\n"),
        )

    def test_engine_error(self):
        # An operation of transducers on the language FAdo makes of a projection.
        result = self.run_script("(define r (nft:compose (nft:project-to a (list 0)) t))", status=2)
        self.assertIn("compose needs a transducer, not a language at 3:11", result.stderr)


if __name__ == "__main__":
    unittest.main()
