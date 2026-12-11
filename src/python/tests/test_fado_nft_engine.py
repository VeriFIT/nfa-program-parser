"""FadoNftEngine's union and concatenation of transducers with an initial or final state without transitions, on
which FAdo 2.2.0's SFT.union and SFT.concat raise DFAstateUnknown."""

import unittest

from tests.support import available


def sft(states, initial, final, transitions):
    from FAdo.transducers import SFT

    aut = SFT()
    aut.States = list(range(states))
    for state in initial:
        aut.addInitial(state)
    for state in final:
        aut.addFinal(state)
    for source, symi, symo, target in transitions:
        aut.addTransition(source, symi, symo, target)
    return aut


@unittest.skipUnless(available("libmata") and available("FAdo"), "FAdo or mata's bindings are not installed")
class LoneStates(unittest.TestCase):
    def setUp(self):
        from pyinterpret.engines.fado_nft_engine import FadoNftEngine

        self.engine = FadoNftEngine()
        # a to b.
        self.a_to_b = sft(2, [0], [1], [(0, "a", "b", 1)])
        # The empty pair, by an initial and final state without transitions.
        self.empty_pair = sft(1, [0], [0], [])

    def assertRelation(self, aut, pairs):
        self.assertFalse(self.engine.is_empty(aut))
        for pair in [("", ""), ("a", "b"), ("a", ""), ("", "b"), ("a", "a")]:
            # evalWordP fails on the empty word (FL.MADFA).
            self.assertEqual(aut.evalWordSlowP(pair), pair in pairs, pair)

    def test_union(self):
        self.assertRelation(self.engine.union(self.a_to_b, self.empty_pair), {("", ""), ("a", "b")})
        self.assertRelation(self.engine.union(self.empty_pair, self.a_to_b), {("", ""), ("a", "b")})
        self.assertRelation(self.engine.union(self.empty_pair, self.empty_pair), {("", "")})
        # An initial state and a final state, neither with transitions, accept nothing.
        self.assertTrue(self.engine.is_empty(self.engine.union(sft(2, [0], [1], []), sft(2, [0], [1], []))))

    def test_concat(self):
        # A final state of lhs unreachable, an initial state of rhs reaching no final state.
        lhs = sft(3, [0], [1, 2], [(0, "a", "b", 1)])
        rhs = sft(2, [0, 1], [0], [])
        self.assertRelation(self.engine.concat(lhs, rhs), {("a", "b")})
        self.assertRelation(self.engine.concat(rhs, lhs), {("a", "b")})
        self.assertTrue(self.engine.is_empty(self.engine.concat(self.a_to_b, sft(1, [0], [], []))))

    def test_operands_unchanged(self):
        lhs = sft(3, [0], [1, 2], [(0, "a", "b", 1)])
        rhs = sft(2, [0, 1], [0], [])
        self.engine.union(lhs, rhs)
        self.engine.concat(lhs, rhs)
        self.assertEqual((lhs.Initial, lhs.Final, rhs.Initial, rhs.Final), ({0}, {1, 2}, {0, 1}, {0}))


if __name__ == "__main__":
    unittest.main()
