import abc
import sys
import inspect
from typing import Any


class EngineMeta(abc.ABCMeta):
    registry: dict[str, 'Engine'] = {}

    def __new__(cls, name, bases, namespace):
        new_cls = super().__new__(cls, name, bases, namespace)
        if not inspect.isabstract(new_cls):
            cls.registry[new_cls.__name__] = new_cls
        return new_cls


class Engine(abc.ABC, metaclass=EngineMeta):
    # Property holding create automata mapping their name to implementation
    automata_db: dict

    @abc.abstractmethod
    def trim(self, lhs: Any):
        pass

    @abc.abstractmethod
    def convert_db(self, db: dict, alphabet) -> Any:
        """Processes loaded db into supported format

        :param db: automata database
        :return: automata database with converted automata
        """
        pass

    @abc.abstractmethod
    def intersection(self, lhs: Any, rhs: Any) -> Any:
        """Implementation of `aut3 = (inter aut1 aut2)` instruction

        Makes intersection of aut1 and aut2 creating automaton in process

        :param lhs: left-hand side of intersection
        :param rhs: right-hand side of intersection
        :return: intersection of two automata
        """
        pass

    @abc.abstractmethod
    def determinize(self, aut1: Any) -> Any:
        """Implementation of `aut2 = determinize aut1` instruction

        Makes deterministic DFA of aut1 creating automaton in process
        """
        pass

    @abc.abstractmethod
    def minimize(self, aut1: Any) -> Any:
        """Implementation of `aut2 = minimize aut1` instruction

        Makes minimal DFA of DFA aut1
        """
        pass

    @abc.abstractmethod
    def union(self, lhs: Any, rhs: Any) -> Any:
        """Implementation of `aut3 = (union aut1 aut2)` instruction

        Makes union of aut1 and aut2 creating automaton in process

        :param lhs: left-hand side of union
        :param rhs: right-hand side of union
        :return: union of two automata
        """
        pass

    @abc.abstractmethod
    def concat(self, lhs: Any, rhs: Any) -> Any:
        """Implementation of `aut3 = (concat  aut1 aut2)` instruction

        Makes concatentation of aut1 and aut2 creating automaton in process

        :param lhs: left-hand side of concat
        :param rhs: right-hand side of concat
        :return: concat of two automata
        """
        pass

    @abc.abstractmethod
    def intersection_all(self, aut_list: list) -> Any:
        """Implementation of `aut3 = (interall)` instruction

        Makes intersection of aut1 and aut2 creating automaton in process

        :param aut_list: list of automata
        :return: intersection of all automata in list
        """
        pass

    @abc.abstractmethod
    def union_all(self, aut_list: list) -> Any:
        """Implementation of `aut3 = (unionall)` instruction

        Makes union of aut1 and aut2 creating automaton in process

        :param aut_list: list of automata
        :return: union of all automata in list
        """
        pass

    @abc.abstractmethod
    def complement(self, lhs: Any, alphabet: Any) -> Any:
        """Implementation of `compl aut1` instruction

        Makes complement of aut1

        :param lhs: left-hand side of complement
        :param alhpabet: alphabet for complement
        :return: complement of two automata
        """
        pass

    @abc.abstractmethod
    def inclusion(self, lhs: Any, rhs: Any) -> Any:
        """Implementation of `incl aut1 aut2` instruction

        Makes inclusion of aut1 and aut2

        :param lhs: left-hand side of inclusion
        :param rhs: right-hand side of inclusion
        :return: inclusion of two automata
        """
        pass

    @abc.abstractmethod
    def is_empty(self, aut: Any) -> bool:
        """Implementation of `is_empty aut3` instruction

        Tests if automaton is empty

        :param aut: tested automaton
        :return: true if automaton is empty
        """
        pass

    @classmethod
    def get_engine(cls, engine_name):
        if engine_name in EngineMeta.registry.keys():
            return EngineMeta.registry[engine_name]()
        else:
            print(f"{engine_name} does not exist")
            sys.exit(1)


class NftEngine(abc.ABC, metaclass=EngineMeta):
    """An engine of the NFT interpreter (interpret.run_nft), the Python counterpart of the C++ NftInstance in
    src/cpp/interpreter/nft_interpreter.h, with the same semantics. A language operand is given as its identity
    transducer; the engine keeps the languages its operations give in whatever form its library has for them.
    The interpreter times the operations, so they must not print, time or modify their inputs."""

    @abc.abstractmethod
    def load(self, files: list[str]) -> list:
        """Every automaton of every file, in order; a file may hold several. Times its parsing and construction."""

    @abc.abstractmethod
    def compose(self, lhs: Any, rhs: Any) -> Any:
        """{(u, w) | (u, v) in lhs, (v, w) in rhs}."""

    @abc.abstractmethod
    def image(self, language: Any, transducer: Any) -> Any:
        """{w | u in language, (u, w) in transducer}."""

    @abc.abstractmethod
    def preimage(self, transducer: Any, language: Any) -> Any:
        """{u | (u, w) in transducer, w in language}."""

    @abc.abstractmethod
    def domain(self, aut: Any) -> Any:
        """The language of the input tape."""

    @abc.abstractmethod
    def range(self, aut: Any) -> Any:
        """The language of the output tape."""

    @abc.abstractmethod
    def invert(self, aut: Any) -> Any:
        """The tapes swapped."""

    @abc.abstractmethod
    def trim(self, aut: Any) -> Any:
        """Without the states on no accepting run."""

    @abc.abstractmethod
    def union(self, lhs: Any, rhs: Any) -> Any:
        pass

    @abc.abstractmethod
    def concat(self, lhs: Any, rhs: Any) -> Any:
        pass

    # Optional operations, which an engine without them leaves unimplemented.
    # They read the transducer as a language of sequences of pairs: two arcs
    # match only when both tapes read the same symbol, and a pair of epsilons
    # is an ordinary letter.
    def inter(self, lhs: Any, rhs: Any) -> Any:
        """The pairs accepted by both, trimmed."""
        raise RuntimeError("inter is not supported by this engine")

    def revert(self, aut: Any) -> Any:
        """The pairs in reverse order, each pair's tapes swapped."""
        raise RuntimeError("revert is not supported by this engine")

    def determinize(self, aut: Any) -> Any:
        """Deterministic, the pairs read as letters."""
        raise RuntimeError("determinize is not supported by this engine")

    def minimize(self, aut: Any) -> Any:
        """The minimal deterministic transducer of the same pair language."""
        raise RuntimeError("minimize is not supported by this engine")

    @abc.abstractmethod
    def is_empty(self, aut: Any) -> bool:
        """No accepted pair or word."""

    @abc.abstractmethod
    def size(self, aut: Any) -> tuple[int, int]:
        """The states and transitions of aut in the library's representation."""

    def write(self, aut: Any, out) -> None:
        """Writes aut to the text stream out as an '@NFT-explicit' section of two levels in mata's symbols
        (nft_load.write_mata_section), a language as its identity; needed by '--dump' only."""
        raise RuntimeError("--dump is not supported by this engine")
