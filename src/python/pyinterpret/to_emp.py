"""Translates a Mata Script program to the .emp program that computes the same, for the interpreters that read
.emp only:

    python -m pyinterpret.to_emp program.matasc > program.emp

It accepts the straight-line part of the portable subset (see pyinterpret.matasc) whose operations .emp has
(src/cpp/interpreter/parser.h). Every automaton is named aut<N>, as the .emp interpreters of other libraries
require: the inputs aut1, aut2, … in the order of their declarations, the results the numbers after them, or
aut0 for the one result over a declare-inputs list, which reads as load_automata. Nested applications get
variables of their own; a check of an emptiness or an inclusion becomes is_empty or incl. time, labels, echo and
number-of-* go away: an .emp interpreter prints its own 'operation' and 'result' records, so the 'operation' of a
translated program also covers its final emptiness or inclusion check. Anything else exits with status 2, naming
the construct.
"""

import sys
from dataclasses import dataclass

from pyinterpret.matasc import SIGNATURES, ScriptError, read_script


@dataclass
class Lazy:
    """A projection or inversion, written only where an operand needs it as an automaton: the language operand of
    an image is the transducer itself, whose input tape is the language (the benchmarks write a language as its
    identity transducer), and an image under an inversion is a preimage."""

    operation: str
    operand: object
    variable: str = None


@dataclass(frozen=True)
class Decision:
    statement: str
    operands: tuple


@dataclass(frozen=True)
class Inputs:
    """The automata of declare-inputs."""


@dataclass(frozen=True)
class Items:
    values: tuple


@dataclass(frozen=True)
class Function:
    name: str


class Dropped:
    """A value no .emp statement can use: a number, a string, a Bool other than a decision."""


DROPPED = Dropped()

# Operations written as one statement over all their operands, and as a chain of binary statements.
NARY = {"nfa:intersection": "inter"}
BINARY = {
    "nfa:union-nondeterministic": "union",
    "nft:union-nondeterministic": "union",
    "nfa:concatenate": "concat",
    "nft:concatenate": "concat",
    "nft:compose": "compose",
}
UNARY = {
    "nfa:complement": "compl",
    "nfa:determinize": "determinize",
    "nfa:minimize": "minimize",
    "nfa:trim": "trim",
    "nft:trim": "trim",
}
EVERY = {"nfa:intersection": "interall", "nfa:union-nondeterministic": "unionall", "nft:compose": "composeall"}
DROPPED_OPERATIONS = {
    "nfa:number-of-states",
    "nfa:number-of-transitions",
    "nft:number-of-states",
    "nft:number-of-transitions",
    "concat",
    "to-string",
    "not",
    "=",
    "+",
    "-",
    "<",
}


def untranslatable(what, node):
    return ScriptError(f"{what} cannot be translated to .emp", node.line, node.column)


class Translator:
    def __init__(self):
        self.lines = []
        self.scopes = [{}]
        self.inputs = 0
        self.results = 0
        self.every = False

    def fresh(self, node):
        if self.every:
            if self.results:
                raise untranslatable("a second operation over the automata of declare-inputs", node)
            self.results = 1
            return "aut0"
        self.results += 1
        return f"aut{self.inputs + self.results}"

    def statement(self, operation, operands, node):
        variable = self.fresh(node)
        self.lines.append(f"{variable} = ({' '.join([operation, *operands])})")
        return variable

    def automaton(self, value, node):
        if isinstance(value, str):
            return value
        if isinstance(value, Lazy):
            if value.variable is None:
                value.variable = self.statement(value.operation, [self.automaton(value.operand, node)], node)
            return value.variable
        raise untranslatable("a value that is not an automaton as an operand", node)

    def language(self, value, node):
        if isinstance(value, Lazy) and value.operation == "domain":
            return self.automaton(value.operand, node)
        return self.automaton(value, node)

    def lookup(self, name):
        for scope in reversed(self.scopes):
            if name in scope:
                return scope[name]
        return Function(name)

    def evaluate(self, node):
        if not hasattr(node, "items"):
            return self.lookup(node.value) if node.kind == "name" else DROPPED
        head, arguments = node.items[0].value, node.items[1:]
        if head == "echo":
            return DROPPED
        if head == "let":
            self.scopes.append({})
            try:
                for binding in node.items[1].items:
                    self.scopes[-1][binding.items[0].value] = self.evaluate(binding.items[1])
                return self.body(node.items[2:])
            finally:
                self.scopes.pop()
        if head == "time":
            return self.body(arguments[1:])
        values = [self.evaluate(argument) for argument in arguments]
        return self.apply(head, values, node)

    def body(self, items):
        value = DROPPED
        for item in items:
            value = self.evaluate(item)
        return value

    def apply(self, head, values, node):
        if head in NARY:
            return self.statement(NARY[head], [self.automaton(value, node) for value in values], node)
        if head in BINARY:
            result = self.automaton(values[0], node)
            for value in values[1:]:
                result = self.statement(BINARY[head], [result, self.automaton(value, node)], node)
            return result
        if head in UNARY:
            return self.statement(UNARY[head], [self.automaton(values[0], node)], node)
        if head == "nft:to-nfa":
            return values[0]
        if head == "nft:invert-levels":
            return Lazy("invert", values[0])
        if head in ("nft:project-to", "nft:project-out"):
            tape = values[1].values if isinstance(values[1], Items) else None
            if tape not in ((0,), (1,)):
                raise untranslatable(f"'{head}' to other levels than (list 0) or (list 1)", node)
            domain = (tape == (0,)) == (head == "nft:project-to")
            return Lazy("domain" if domain else "range", values[0])
        if head == "nft:apply":
            transducer, language = values
            if isinstance(transducer, Lazy) and transducer.operation == "invert" and transducer.variable is None:
                return self.statement(
                    "preimage", [self.automaton(transducer.operand, node), self.language(language, node)], node
                )
            return self.statement("image", [self.language(language, node), self.automaton(transducer, node)], node)
        if head in ("nfa:language-empty?", "nft:language-empty?"):
            return Decision("is_empty", (values[0],))
        if head == "nfa:included?":
            return Decision("incl", tuple(values))
        if head == "check":
            decision = values[-1]
            if not isinstance(decision, Decision):
                raise untranslatable("a check of anything but an emptiness or an inclusion", node)
            operands = [self.automaton(value, node) for value in decision.operands]
            self.lines.append(' '.join([decision.statement, *operands]))
            return DROPPED
        if head == "list":
            # Only an integer literal survives as itself: the levels of a projection.
            return Items(
                tuple(
                    argument.value if not hasattr(argument, "items") and argument.kind == "int" else value
                    for argument, value in zip(node.items[1:], values)
                )
            )
        if head == "list:reduce":
            function, items = values
            if not isinstance(function, Function):
                raise untranslatable("list:reduce of a value that is not an operation", node)
            if isinstance(items, Inputs):
                if function.name not in EVERY:
                    raise untranslatable(f"list:reduce of '{function.name}' over declare-inputs", node)
                return self.statement(EVERY[function.name], [], node)
            if isinstance(items, Items) and items.values:
                result = items.values[0]
                for value in items.values[1:]:
                    result = self.apply(function.name, [result, value], node)
                return result
            raise untranslatable("list:reduce of anything but a list or declare-inputs", node)
        if head in DROPPED_OPERATIONS:
            return DROPPED
        raise untranslatable(f"'{head}'", node)

    def translate(self, program):
        for form in program:
            kind = form[0]
            if kind == "input":
                declaration = form[1]
                if declaration.variadic:
                    if self.inputs or self.every:
                        raise untranslatable("declare-inputs next to other input declarations", declaration.node)
                    self.every = True
                    self.lines.append("load_automata")
                    self.scopes[0][declaration.name] = Inputs()
                else:
                    if self.every:
                        raise untranslatable("declare-input next to declare-inputs", declaration.node)
                    self.inputs += 1
                    variable = f"aut{self.inputs}"
                    self.lines.append(f"load_automaton {variable}")
                    self.scopes[0][declaration.name] = variable
            elif kind == "param":
                self.scopes[0][form[1].name] = DROPPED
            elif kind == "define":
                value = self.evaluate(form[2])
                self.scopes[0][form[1]] = value
            elif kind == "expression":
                self.evaluate(form[1])
            elif kind == "exit":
                break
        return self.lines


def translate(path):
    """The lines of the .emp program the script at path translates to."""
    return Translator().translate(read_script(path, set(SIGNATURES)))


def main(arguments=None):
    arguments = sys.argv[1:] if arguments is None else arguments
    if len(arguments) != 1:
        print("usage: python -m pyinterpret.to_emp <program.matasc>", file=sys.stderr)
        return 2
    try:
        lines = translate(arguments[0])
    except ScriptError as error:
        print(f"error: {error}", file=sys.stderr)
        return 2
    for line in lines:
        print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
