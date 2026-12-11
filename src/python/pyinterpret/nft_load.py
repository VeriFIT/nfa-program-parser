"""Loading of the transducers of an NFT program as src/cpp/utils/nft_load.hh does it for the C++ interpreters:
every '@NFT-explicit' section of every '.mata' file, read by mata's bindings ('mataparsing'), as a
PairTransducer ('pairconversion'), from which an engine builds its own transducer ('construction')."""

from dataclasses import dataclass, field

import libmata.nft.nft as mata_nft

from pyinterpret.utils import measure

EPSILON = mata_nft.epsilon()
DONT_CARE = mata_nft.dont_care()


@dataclass
class PairTransducer:
    """A transducer of two tapes whose transitions (source, input, output, target) read a mata symbol or EPSILON
    on each tape; states 0..num_of_states-1."""

    num_of_states: int = 0
    initial: list = field(default_factory=list)
    final: list = field(default_factory=list)
    transitions: list = field(default_factory=list)


def sections(path):
    """The sections of the '.mata' file path, each starting at its '@' line."""
    with open(path, 'r') as handle:
        lines = handle.read().splitlines(keepends=True)
    starts = [i for i, line in enumerate(lines) if line.startswith('@')]
    return [''.join(lines[start:end]) for start, end in zip(starts, starts[1:] + [len(lines)])]


def load_nft_sections(files):
    """Every section of every file of files, in order, as a mata NFT, symbols read as the numbers they are written
    as and '<eps>' as EPSILON. Times 'mataparsing'."""

    def parse():
        nfts = []
        for path in files:
            for section in sections(path):
                if not section[1:].startswith('NFT'):
                    raise RuntimeError(f"{path}: a section is not an NFT")
                nfts.append(mata_nft.parse_from_mata_string(section))
        return nfts

    return measure("mataparsing", parse)


def to_pair_transducer(nft):
    """nft, an NFT of two levels, as a PairTransducer, as bench::to_pair_transducer() makes it: its states of
    level 0, and a transition for every two consecutive transitions through a state of level 1. A jump, a
    transition from level 0 to level 0, reads its symbol on both tapes, as JumpMode::RepeatSymbol reads it."""
    levels = nft.levels
    if levels.num_of_levels != 2:
        raise RuntimeError(f"an NFT of {levels.num_of_levels} levels is not a transducer of two tapes")
    level = list(levels)
    num_of_states = nft.num_of_states()
    post = [[] for _ in range(num_of_states)]
    for transition in nft.delta:
        post[transition.source].append((transition.symbol, transition.target))

    def check_symbol(symbol):
        if symbol == DONT_CARE:
            raise RuntimeError("DONT_CARE has no pair form")

    result = PairTransducer()
    renaming = {}

    def rename(state):
        if state not in renaming:
            renaming[state] = result.num_of_states
            result.num_of_states += 1
        return renaming[state]

    for source in range(num_of_states):
        if level[source] != 0:
            continue
        for first, middle in post[source]:
            check_symbol(first)
            if level[middle] == 0:
                result.transitions.append((rename(source), first, first, rename(middle)))
                continue
            for second, target in post[middle]:
                check_symbol(second)
                if level[target] != 0:
                    raise RuntimeError("a transition from level 1 to level 1")
                result.transitions.append((rename(source), first, second, rename(target)))
    for name, states in (("initial", nft.initial_states), ("final", nft.final_states)):
        for state in states:
            if level[state] != 0:
                raise RuntimeError(f"a {name} state of level 1")
            getattr(result, name).append(rename(state))
    return result


def load_through_pairs(files, convert):
    """Every section of every file, converted by mata (timed as 'mataparsing' and 'pairconversion') and then by
    convert, which takes a PairTransducer and times its construction itself as 'construction'."""
    nfts = load_nft_sections(files)
    pairs = measure("pairconversion", lambda: [to_pair_transducer(nft) for nft in nfts])
    return [convert(pair) for pair in pairs]


def write_mata_section(out, pair):
    """Writes pair as an '@NFT-explicit' section of two levels, as bench::write_mata_section() does: a state of
    level 1 for every transition, '<eps>' for EPSILON."""

    def symbol(value):
        return "<eps>" if value == EPSILON else str(value)

    states = pair.num_of_states + len(pair.transitions)
    lines = [
        "@NFT-explicit",
        "%Alphabet-auto",
        "%Initial" + "".join(f" q{state}" for state in pair.initial),
        "%Final" + "".join(f" q{state}" for state in pair.final),
        "%Levels" + "".join(f" q{state}:{0 if state < pair.num_of_states else 1}" for state in range(states)),
        "%LevelsNum 2",
    ]
    for middle, (source, symi, symo, target) in enumerate(pair.transitions, start=pair.num_of_states):
        lines.append(f"q{source} {symbol(symi)} q{middle}")
        lines.append(f"q{middle} {symbol(symo)} q{target}")
    out.write("\n".join(lines) + "\n")
