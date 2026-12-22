"""The NFT interpreter's engine on FAdo's transducers.

A transducer is an FAdo.transducers.SFT, whose transitions read one symbol or Epsilon on each tape; a language is
an FAdo.fa.NFA, possibly with Epsilon transitions, the form FAdo's projections and applications give. Symbols are
the decimal strings of mata's symbols.

Where FAdo's work differs from mata's:
  - compose, image and preimage handle epsilon by adding (Epsilon, Epsilon) loops to every state of the other
    operand, so the result may read a pair along several paths.
  - image (SFT.inIntersection) allocates every pair of states upfront, reachable or not.
  - union/concat on transducers keep both operands whole, as mata's do, but for the useless states _concat drops;
    on languages FAdo's NFA operations add fresh initial/final states linked by Epsilon.
"""

from typing import Any

from FAdo import transducers
from FAdo.common import Epsilon

import pyinterpret.engines.base as engine_base
from pyinterpret.nft_load import EPSILON, PairTransducer, load_through_pairs, write_mata_section
from pyinterpret.utils import measure


def _symbol(symbol):
    return Epsilon if symbol == EPSILON else str(symbol)


def _is_transducer(aut):
    # SFT derives from fa.NFA, so an NFA is a language only when it is not an SFT.
    return isinstance(aut, transducers.SFT)


def _transducer(aut, operation):
    if not _is_transducer(aut):
        raise RuntimeError(f"{operation} needs a transducer, not a language")
    return aut


def _language(aut):
    """The language of aut, an identity transducer or a language, as a fresh NFA: FAdo renames the states of the
    NFA it is given in place."""
    return aut.toInNFA() if _is_transducer(aut) else aut.dup()


def _same_kind(lhs, rhs, operation):
    if _is_transducer(lhs) != _is_transducer(rhs):
        raise RuntimeError(f"{operation} of a transducer and a language")


def _copy(aut):
    """A copy of aut to transform in place. SFT.dup() looks every state up by name in the state list, quadratic
    time that would dominate the trim."""
    if not _is_transducer(aut):
        return aut.dup()
    new = transducers.SFT()
    new.setSigma(set(aut.Sigma))
    new.setOutput(aut.Output)
    new.States = list(aut.States)
    new.Initial = set(aut.Initial)
    new.Final = set(aut.Final)
    new.delta = {source: {symbol: set(post) for symbol, post in posts.items()} for source, posts in aut.delta.items()}
    return new


def _lone(aut, states):
    """The states among states that no transition of aut leaves or enters."""
    lone = {state for state in states if not any(aut.delta.get(state, {}).values())}
    if lone:
        lone -= {target for posts in aut.delta.values() for post in posts.values() for _, target in post}
    return lone


def _union(lhs, rhs):
    """lhs.union(rhs). FAdo 2.2.0's SFT.union looks the initial and final states of rhs up in its result without
    creating them, raising DFAstateUnknown for one no transition created; it is left out of rhs and added after."""
    lone = _lone(rhs, rhs.Initial | rhs.Final)
    if not lone:
        return lhs.union(rhs)
    stripped = _copy(rhs)
    stripped.Initial -= lone
    stripped.Final -= lone
    new = lhs.union(stripped)
    for state in lone:
        index = new.addState((1, rhs.States[state]))
        if state in rhs.Initial:
            new.addInitial(index)
        if state in rhs.Final:
            new.addFinal(index)
    return new


def _concat(lhs, rhs):
    """lhs.concat(rhs). FAdo 2.2.0's SFT.concat looks the final states of lhs and the initial states of rhs up in its
    result without creating them, unless they are initial in lhs or final in rhs. Without transitions, such a final
    state is unreachable and such an initial state reaches no final state, so they are dropped."""
    unreachable = _lone(lhs, lhs.Final - lhs.Initial)
    if unreachable:
        lhs = _copy(lhs)
        lhs.Final -= unreachable
    dead = _lone(rhs, rhs.Initial - rhs.Final)
    if dead:
        rhs = _copy(rhs)
        rhs.Initial -= dead
    return lhs.concat(rhs)


def _construct(pair):
    def build():
        sft = transducers.SFT()
        # The dense names at once: addState() searches the whole state list for every name it adds.
        sft.States = list(range(pair.num_of_states))
        for state in pair.initial:
            sft.addInitial(state)
        for state in pair.final:
            sft.addFinal(state)
        for source, symi, symo, target in pair.transitions:
            sft.addTransition(source, _symbol(symi), _symbol(symo), target)
        return sft

    return measure("construction", build)


class FadoNftEngine(engine_base.NftEngine):
    def load(self, files: list[str]) -> list:
        return load_through_pairs(files, _construct)

    def compose(self, lhs: Any, rhs: Any) -> Any:
        return _transducer(lhs, "compose").composition(_transducer(rhs, "compose"))

    def image(self, language: Any, transducer: Any) -> Any:
        return _transducer(transducer, "image").runOnNFA(_language(language))

    def preimage(self, transducer: Any, language: Any) -> Any:
        return _transducer(transducer, "preimage").outIntersection(_language(language)).toInNFA()

    def domain(self, aut: Any) -> Any:
        return _transducer(aut, "domain").toInNFA()

    def range(self, aut: Any) -> Any:
        return _transducer(aut, "range").toOutNFA()

    def invert(self, aut: Any) -> Any:
        return _transducer(aut, "invert").inverse()

    def trim(self, aut: Any) -> Any:
        # trim() works in place.
        return _copy(aut).trim()

    def revert(self, aut: Any) -> Any:
        # reversal() reverses the transitions and swaps the tapes of every
        # pair, as mata's revert(); FAdo has no pair-label intersection,
        # determinization or minimization of transducers.
        return _transducer(aut, "revert").reversal()

    def union(self, lhs: Any, rhs: Any) -> Any:
        _same_kind(lhs, rhs, "union")
        return _union(lhs, rhs) if _is_transducer(lhs) else lhs | rhs

    def concat(self, lhs: Any, rhs: Any) -> Any:
        _same_kind(lhs, rhs, "concat")
        return _concat(lhs, rhs) if _is_transducer(lhs) else lhs.concat(rhs)

    def is_empty(self, aut: Any) -> bool:
        # NFA.initialComp(), under emptyP(), raises IndexError on an automaton without initial states.
        return not aut.Initial or aut.emptyP()

    def size(self, aut: Any) -> tuple[int, int]:
        return len(aut.States), sum(len(post) for posts in aut.delta.values() for post in posts.values())

    def write(self, aut: Any, out) -> None:
        def symbol(value):
            return EPSILON if value == Epsilon else int(value)

        pair = PairTransducer(len(aut.States), sorted(aut.Initial), sorted(aut.Final))
        transducer = _is_transducer(aut)
        for source, posts in aut.delta.items():
            for symi, post in posts.items():
                for item in post:
                    symo, target = item if transducer else (symi, item)
                    pair.transitions.append((source, symbol(symi), symbol(symo), target))
        write_mata_section(out, pair)
