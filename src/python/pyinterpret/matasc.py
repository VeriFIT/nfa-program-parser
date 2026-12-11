"""Mata Script (.matasc) on the Python engines: the portable subset of the script language of mata
(docs/src/script-language.md of VeriFIT/mata) that every interpreter of this harness implements.

A script declares its inputs, which the engine's own loader loads (printing its records) before the first form
that is not a declaration or an option runs; its operations map onto the engine's methods, whose own output is
suppressed. Anything outside the subset, or an operation the engine lacks, is rejected before any automaton is
loaded. Exit status: 0, 1 if an assertion failed, 2 on an error.
"""

import contextlib
import os
import sys
import tempfile
import time
from dataclasses import dataclass

from pyinterpret.utils import time_auto


class ScriptError(Exception):
    def __init__(self, message, line=None, column=None):
        super().__init__(message)
        self.message, self.line, self.column = message, line, column

    def __str__(self):
        return self.message if self.line is None else f"{self.message} at {self.line}:{self.column}"


def unsupported(name, node=None):
    return ScriptError(f"operation '{name}' is not supported by this interpreter", *position(node))


def position(node):
    return (node.line, node.column) if node is not None else (None, None)


# ---------------------------------------------------------------------------------------------------------------
# Reading


@dataclass(frozen=True)
class Atom:
    """A token other than a parenthesis: kind is name, keyword, input, int, string, bool or none."""

    kind: str
    value: object
    line: int
    column: int


@dataclass(frozen=True)
class Form:
    """A parenthesised sequence."""

    items: tuple
    line: int
    column: int


def is_name_char(c):
    return c.isalnum() or c in "-_?!*+/<=>.:"


def lex(source):
    """The tokens of source: Atoms, and ('(' | ')', line, column) tuples for the parentheses."""
    tokens, offset, line, column = [], 0, 1, 1

    def peek():
        return source[offset] if offset < len(source) else None

    def bump():
        nonlocal offset, line, column
        c = source[offset]
        offset += 1
        if c == '\n':
            line, column = line + 1, 1
        else:
            column += 1
        return c

    def take_name():
        start = offset
        while peek() is not None and is_name_char(peek()):
            bump()
        return source[start:offset]

    if source.startswith("#!"):
        while peek() not in (None, '\n'):
            bump()
    while True:
        while True:
            while peek() is not None and peek().isspace():
                bump()
            if peek() != ';':
                break
            while peek() not in (None, '\n'):
                bump()
        at, c = (line, column), peek()
        if c is None:
            return tokens
        if c in "()":
            bump()
            tokens.append((c, *at))
        elif c == '"':
            bump()
            value = []
            while True:
                if peek() is None:
                    raise ScriptError("unterminated string", *at)
                c = bump()
                if c == '"':
                    if peek() != '"':
                        break
                    bump()
                value.append(c)
            tokens.append(Atom("string", ''.join(value), *at))
        elif c in ":$":
            bump()
            name = take_name()
            what = "keyword" if c == ':' else "input"
            if not name:
                raise ScriptError(f"expected {'input reference' if c == '$' else what} name", *at)
            tokens.append(Atom(what, name, *at))
        elif c.isdigit():
            word = take_name()
            if not word.isdigit():
                raise ScriptError(f"invalid integer '{word}'", *at)
            tokens.append(Atom("int", int(word), *at))
        elif is_name_char(c):
            name = take_name()
            if name in ("true", "false"):
                tokens.append(Atom("bool", name == "true", *at))
            elif name == "none":
                tokens.append(Atom("none", None, *at))
            else:
                tokens.append(Atom("name", name, *at))
        else:
            raise ScriptError(f"unexpected character '{c}'", *at)


def parse(source):
    """The top-level forms of source."""
    stack = [[]]
    opened = []
    for token in lex(source):
        if isinstance(token, Atom):
            stack[-1].append(token)
        elif token[0] == '(':
            stack.append([])
            opened.append(token[1:])
        else:
            if not opened:
                raise ScriptError("unexpected ')'", *token[1:])
            items = stack.pop()
            stack[-1].append(Form(tuple(items), *opened.pop()))
    if opened:
        raise ScriptError("unclosed '('", *opened[-1])
    return stack[0]


# ---------------------------------------------------------------------------------------------------------------
# Checking

# name: (fewest arguments, most or None, sorts of the arguments: 'a' automaton, 'l' list, 'x' any; the last one
# repeats).
SIGNATURES = {
    "nfa:intersection": (2, None, "a"),
    "nfa:union-nondeterministic": (2, None, "a"),
    "nfa:concatenate": (2, None, "a"),
    "nfa:complement": (1, 1, "a"),
    "nfa:determinize": (1, 1, "a"),
    "nfa:minimize": (1, 1, "a"),
    "nfa:language-empty?": (1, 1, "a"),
    "nfa:included?": (2, 2, "a"),
    "nfa:equivalent?": (2, 2, "a"),
    "nfa:trim": (1, 1, "a"),
    "nfa:number-of-states": (1, 1, "a"),
    "nfa:number-of-transitions": (1, 1, "a"),
    "nft:compose": (2, None, "a"),
    "nft:apply": (2, 2, "a"),
    "nft:project-to": (2, 2, "al"),
    "nft:project-out": (2, 2, "al"),
    "nft:invert-levels": (1, 1, "a"),
    "nft:trim": (1, 1, "a"),
    "nft:union-nondeterministic": (2, None, "a"),
    "nft:concatenate": (2, None, "a"),
    "nft:language-empty?": (1, 1, "a"),
    "nft:number-of-states": (1, 1, "a"),
    "nft:number-of-transitions": (1, 1, "a"),
    "nft:to-nfa": (1, 1, "a"),
    "list:reduce": (2, 2, "xl"),
    "list:nth": (2, 2, "lx"),
    "list:length": (1, 1, "l"),
    "list:take": (2, 2, "lx"),
    "list:drop": (2, 2, "lx"),
    "list": (0, None, "x"),
    "concat": (0, None, "x"),
    "to-string": (1, 1, "x"),
    "not": (1, 1, "x"),
    "=": (2, 2, "x"),
    "+": (2, 2, "x"),
    "-": (2, 2, "x"),
    "<": (2, 2, "x"),
    "echo": (1, 1, "x"),
    "check": (1, 2, "x"),
    "assert": (1, 1, "x"),
}
CORE = {name for name in SIGNATURES if not name.startswith(("nfa:", "nft:"))}

INPUT_SORTS = ("Nfa", "Nft", "Automaton")
PARAMETER_SORTS = ("String", "Int", "Bool")
OPTIONS = ("time-repeat", "time-operations", "alphabet")


@dataclass(frozen=True)
class Declaration:
    """A declare-input (variadic False) or declare-inputs."""

    name: str
    sort: str
    variadic: bool
    node: Form


@dataclass(frozen=True)
class Parameter:
    name: str
    sort: str
    default: object
    node: Form


def warn(message, node):
    print(f"warning: {message} at {node.line}:{node.column}", file=sys.stderr)


class Checker:
    """Checks a parsed script against the operations names (a subset of SIGNATURES) before it runs and returns it
    prepared for evaluation: '->' unfolded, hints dropped (with a warning), every name known."""

    def __init__(self, operations, input_sorts=INPUT_SORTS):
        self.operations = operations
        self.input_sorts = input_sorts
        self.scopes = [set()]

    def known(self, name):
        return any(name in scope for scope in self.scopes)

    def bind(self, name, node):
        if name in self.scopes[-1]:
            raise ScriptError(f"'{name}' is already defined", node.line, node.column)
        if name in SIGNATURES:
            raise ScriptError(f"'{name}' is the name of an operation", node.line, node.column)
        self.scopes[-1].add(name)

    def script(self, forms):
        """[(kind, ...)] of the top-level forms: ('option', keyword, expression), ('input', Declaration),
        ('param', Parameter), ('define', name, expression), ('exit',), ('expression', expression)."""
        program, declarations_open = [], True
        for index, form in enumerate(forms):
            head = (
                form.items[0].value
                if isinstance(form, Form)
                and form.items
                and isinstance(form.items[0], Atom)
                and form.items[0].kind == "name"
                else None
            )
            if head == "mata-script":
                if index != 0:
                    raise ScriptError("mata-script must be the first form", form.line, form.column)
                self.header(form)
            elif head in ("set-option", "set-info"):
                if len(form.items) != 3 or form.items[1].__class__ is not Atom or form.items[1].kind != "keyword":
                    raise ScriptError(f"{head} needs a keyword and a value", form.line, form.column)
                keyword = form.items[1].value
                if head == "set-option":
                    if keyword not in OPTIONS:
                        raise ScriptError(
                            f"option :{keyword} is not supported by this interpreter", form.line, form.column
                        )
                    program.append(("option", keyword, self.expression(form.items[2]), form))
            elif head in ("declare-input", "declare-inputs", "declare-param"):
                if not declarations_open:
                    raise ScriptError(
                        "declarations must come before every form other than set-option and set-info",
                        form.line,
                        form.column,
                    )
                program.append(self.declaration(head, form))
            else:
                declarations_open = False
                if head == "define":
                    program.append(self.define(form))
                elif head == "exit":
                    if len(form.items) != 1:
                        raise ScriptError("exit takes no arguments", form.line, form.column)
                    program.append(("exit", form))
                elif head in ("push", "pop", "reset"):
                    raise unsupported(head, form)
                else:
                    program.append(("expression", self.expression(form), form))
        return program

    def header(self, form):
        items = form.items[1:]
        if not items or not isinstance(items[0], Atom) or items[0].kind != "string":
            raise ScriptError("mata-script needs the language version", form.line, form.column)
        if items[0].value != "0.1.0":
            raise ScriptError(
                f"language version '{items[0].value}' is not supported by this interpreter",
                items[0].line,
                items[0].column,
            )
        rest = items[1:]
        while rest:
            keyword = rest[0]
            if (
                not isinstance(keyword, Atom)
                or keyword.kind != "keyword"
                or len(rest) < 2
                or keyword.value not in ("requires", "profile")
            ):
                raise ScriptError(
                    "mata-script takes :requires (names…) and :profile name",
                    getattr(keyword, "line", form.line),
                    getattr(keyword, "column", form.column),
                )
            rest = rest[2:]

    def declaration(self, head, form):
        if head == "declare-param":
            if len(form.items) not in (3, 4):
                raise ScriptError("declare-param needs a name, a sort and maybe a default", form.line, form.column)
        elif len(form.items) != 3:
            raise ScriptError(f"{head} needs a name and a sort", form.line, form.column)
        name, sort = form.items[1], form.items[2]
        if not isinstance(name, Atom) or name.kind != "name":
            raise ScriptError(f"{head} needs a name", form.line, form.column)
        if head == "declare-param":
            if not isinstance(sort, Atom) or sort.value not in PARAMETER_SORTS:
                raise ScriptError("a parameter is a String, an Int or a Bool", sort.line, sort.column)
            default = self.expression(form.items[3]) if len(form.items) == 4 else None
            self.bind(name.value, name)
            return ("param", Parameter(name.value, sort.value, default, form))
        variadic = head == "declare-inputs"
        if variadic:
            if not isinstance(sort, Form) or len(sort.items) != 2 or getattr(sort.items[0], "value", None) != "List":
                raise ScriptError("declare-inputs needs a list of Nfa, Nft, or Automaton", sort.line, sort.column)
            sort = sort.items[1]
        if not isinstance(sort, Atom) or sort.value not in INPUT_SORTS:
            raise ScriptError("an input is an Nfa, an Nft, or an Automaton", sort.line, sort.column)
        if sort.value not in self.input_sorts:
            raise ScriptError(f"sort '{sort.value}' is not supported by this interpreter", sort.line, sort.column)
        self.bind(name.value, name)
        return ("input", Declaration(name.value, sort.value, variadic, form))

    def define(self, form):
        if len(form.items) >= 2 and isinstance(form.items[1], Form):
            raise ScriptError("function definitions are not supported by this interpreter", form.line, form.column)
        if len(form.items) != 3 or not isinstance(form.items[1], Atom) or form.items[1].kind != "name":
            raise ScriptError("define needs a name and a value", form.line, form.column)
        value = self.expression(form.items[2])
        self.bind(form.items[1].value, form.items[1])
        return ("define", form.items[1].value, value, form)

    def expression(self, node):
        if isinstance(node, Atom):
            if node.kind == "name":
                if self.known(node.value):
                    return node
                if node.value in self.operations:
                    return node
                if node.value in SIGNATURES or ':' in node.value:
                    raise unsupported(node.value, node)
                raise ScriptError(f"unknown name '{node.value}'", node.line, node.column)
            if node.kind == "keyword":
                raise ScriptError(f"unexpected keyword :{node.value}", node.line, node.column)
            if node.kind == "input":
                raise ScriptError("input references are not supported by this interpreter", node.line, node.column)
            if node.kind == "none":
                raise ScriptError("'none' is not supported by this interpreter", node.line, node.column)
            return node
        if not node.items:
            raise ScriptError("an empty application", node.line, node.column)
        head = node.items[0]
        if not isinstance(head, Atom) or head.kind != "name":
            raise ScriptError("an application needs an operation name", node.line, node.column)
        name = head.value
        if name == "->":
            return self.expression(self.thread(node))
        if name == "let":
            return self.let(node)
        if name == "time":
            if len(node.items) < 3:
                raise ScriptError("time needs a label and an expression", node.line, node.column)
            return Form((head,) + tuple(self.expression(item) for item in node.items[1:]), node.line, node.column)
        if self.known(name):
            raise ScriptError(f"'{name}' is not an operation", head.line, head.column)
        if name not in self.operations:
            raise unsupported(name, head)
        arguments = []
        items = list(node.items[1:])
        while items:
            item = items.pop(0)
            if isinstance(item, Atom) and item.kind == "keyword":
                if not items:
                    raise ScriptError(f"the keyword :{item.value} has no value", item.line, item.column)
                hint = items.pop(0)
                if not all(isinstance(rest, Atom) and rest.kind == "keyword" for rest in items[::2]):
                    raise ScriptError("a positional argument after keyword arguments", node.line, node.column)
                self.expression(hint)
                warn(f"the hint :{item.value} of '{name}' is ignored by this interpreter", item)
            else:
                arguments.append(self.expression(item))
        fewest, most, _ = SIGNATURES[name]
        if len(arguments) < fewest or (most is not None and len(arguments) > most):
            expected = (
                f"{fewest}" if fewest == most else f"at least {fewest}" if most is None else f"{fewest} to {most}"
            )
            raise ScriptError(f"'{name}' takes {expected} arguments, not {len(arguments)}", node.line, node.column)
        return Form((head, *arguments), node.line, node.column)

    @staticmethod
    def thread(node):
        """(-> x f (g a)) as (g (f x) a)."""
        if len(node.items) < 2:
            raise ScriptError("-> needs a value", node.line, node.column)
        value = node.items[1]
        for step in node.items[2:]:
            if isinstance(step, Atom) and step.kind == "name":
                value = Form((step, value), step.line, step.column)
            elif isinstance(step, Form) and step.items:
                value = Form((step.items[0], value, *step.items[1:]), step.line, step.column)
            else:
                raise ScriptError("a step of -> is a name or an application", step.line, step.column)
        return value

    def let(self, node):
        if len(node.items) < 3 or not isinstance(node.items[1], Form):
            raise ScriptError("let needs a binding list and a body", node.line, node.column)
        self.scopes.append(set())
        try:
            bindings = []
            for binding in node.items[1].items:
                if (
                    not isinstance(binding, Form)
                    or len(binding.items) != 2
                    or not isinstance(binding.items[0], Atom)
                    or binding.items[0].kind != "name"
                ):
                    raise ScriptError("a let binding is (name value)", binding.line, binding.column)
                value = self.expression(binding.items[1])
                name = binding.items[0].value
                if name in SIGNATURES:
                    raise ScriptError(f"'{name}' is the name of an operation", binding.line, binding.column)
                self.scopes[-1].add(name)
                bindings.append(Form((binding.items[0], value), binding.line, binding.column))
            body = tuple(self.expression(item) for item in node.items[2:])
        finally:
            self.scopes.pop()
        return Form(
            (node.items[0], Form(tuple(bindings), node.items[1].line, node.items[1].column), *body),
            node.line,
            node.column,
        )


def check_parameters(program, given):
    declared = {form[1].name for form in program if form[0] == "param"}
    for name in given:
        if name not in declared:
            raise ScriptError(f"--param {name}: the script declares no such parameter")


def read_script(path, operations, input_sorts=INPUT_SORTS):
    try:
        with open(path, 'r') as handle:
            source = handle.read()
    except OSError as error:
        raise ScriptError(f"could not open file {path}: {error.strerror}")
    return Checker(operations, input_sorts).script(parse(source))


# ---------------------------------------------------------------------------------------------------------------
# Engines


class _Discard:
    def write(self, text):
        return len(text)

    def flush(self):
        pass


DISCARD = _Discard()


def fold(call, operands):
    result = operands[0]
    for operand in operands[1:]:
        result = call(result, operand)
    return result


def levels(name, value):
    if not all(type(level) is int for level in value) or len(value) != 1 or value[0] not in (0, 1):
        raise ScriptError(f"'{name}' of a transducer of two levels takes (list 0) or (list 1)")
    return value[0]


class NfaBackend:
    """An engine_base.Engine: the operations of the NFA interpreters, on the automata the emp loader gives."""

    input_sorts = ("Nfa", "Automaton")

    def __init__(self, engine):
        self.engine = engine
        self.alphabet = None
        e = engine
        self.calls = {
            "nfa:intersection": lambda lib, args: fold(lambda a, b: lib(lambda: e.intersection(a, b)), args),
            "nfa:union-nondeterministic": lambda lib, args: fold(lambda a, b: lib(lambda: e.union(a, b)), args),
            "nfa:concatenate": lambda lib, args: fold(lambda a, b: lib(lambda: e.concat(a, b)), args),
            "nfa:complement": lambda lib, args: lib(lambda: e.complement(args[0], self.alphabet)),
            "nfa:determinize": lambda lib, args: lib(lambda: e.determinize(args[0])),
            "nfa:minimize": lambda lib, args: lib(lambda: e.minimize(args[0])),
            "nfa:language-empty?": lambda lib, args: lib(lambda: bool(e.is_empty(args[0]))),
            "nfa:included?": lambda lib, args: lib(lambda: bool(e.inclusion(args[0], args[1]))),
            # is_included both ways: two calls, whatever the first answers.
            "nfa:equivalent?": lambda lib, args: lib(
                lambda: all([bool(e.inclusion(args[0], args[1])), bool(e.inclusion(args[1], args[0]))])
            ),
        }

    def load(self, files):
        from pyinterpret import interpret
        from pyinterpret.nft_load import sections

        # mata's loader takes one automaton per file: a file of several sections goes in as one file per section.
        with tempfile.TemporaryDirectory() as directory:
            paths = []
            for path in files:
                parts = sections(path)
                if len(parts) <= 1:
                    paths.append(path)
                    continue
                for index, part in enumerate(parts):
                    split = os.path.join(directory, f"{len(paths)}-{index}.mata")
                    with open(split, 'w') as handle:
                        handle.write(part)
                    paths.append(split)
            alphabet, db = interpret.load_automata_db([f"aut{i}" for i in range(len(paths))], paths)
        self.alphabet = alphabet
        return list(self.engine.convert_db(db, alphabet).values())


class NftBackend:
    """An engine_base.NftEngine: the operations of the NFT interpreters; a language is whatever the engine's
    operations give for it, nft:to-nfa keeps a value as it is."""

    input_sorts = INPUT_SORTS

    def __init__(self, engine):
        self.engine = e = engine

        def size(index):
            return lambda lib, args: lib(lambda: e.size(args[0])[index])

        def project(keep_input_tape):
            def call(lib, args):
                tape = levels("nft:project-to" if keep_input_tape else "nft:project-out", args[1])
                domain = (tape == 0) == keep_input_tape
                return lib(lambda: e.domain(args[0]) if domain else e.range(args[0]))

            return call

        union = lambda lib, args: fold(lambda a, b: lib(lambda: e.union(a, b)), args)
        concat = lambda lib, args: fold(lambda a, b: lib(lambda: e.concat(a, b)), args)
        empty = lambda lib, args: lib(lambda: bool(e.is_empty(args[0])))
        trim = lambda lib, args: lib(lambda: e.trim(args[0]))
        self.calls = {
            "nfa:union-nondeterministic": union,
            "nfa:concatenate": concat,
            "nfa:language-empty?": empty,
            "nfa:trim": trim,
            "nfa:number-of-states": size(0),
            "nfa:number-of-transitions": size(1),
            "nft:compose": lambda lib, args: fold(lambda a, b: lib(lambda: e.compose(a, b)), args),
            "nft:apply": lambda lib, args: lib(lambda: e.image(args[1], args[0])),
            "nft:project-to": project(True),
            "nft:project-out": project(False),
            "nft:invert-levels": lambda lib, args: lib(lambda: e.invert(args[0])),
            "nft:trim": trim,
            "nft:union-nondeterministic": union,
            "nft:concatenate": concat,
            "nft:language-empty?": empty,
            "nft:number-of-states": size(0),
            "nft:number-of-transitions": size(1),
            "nft:to-nfa": None,
        }

    def load(self, files):
        return self.engine.load(files)


# ---------------------------------------------------------------------------------------------------------------
# Evaluation


@dataclass(frozen=True)
class Operation:
    """An operation as a value, as list:reduce takes it."""

    name: str


def sort_of(value):
    if isinstance(value, bool):
        return "Bool"
    if isinstance(value, int):
        return "Int"
    if isinstance(value, str):
        return "String"
    if isinstance(value, tuple):
        return "List"
    if isinstance(value, Operation):
        return "Function"
    return "Automaton"


def text_of(value):
    sort = sort_of(value)
    if sort == "Bool":
        return "true" if value else "false"
    if sort in ("Int", "String"):
        return str(value)
    if sort == "List":
        return "(" + " ".join(text_of(item) for item in value) + ")"
    raise ScriptError(f"to-string of a {sort} is not supported by this interpreter")


def expect(value, sort, name):
    if sort_of(value) != sort:
        raise ScriptError(f"'{name}' needs a {sort}, not a {sort_of(value)}")
    return value


class Interpreter:
    def __init__(self, backend, parameters):
        self.backend = backend
        self.parameters = parameters
        self.scopes = [{}]
        self.labels = set()
        self.quiet = 0
        self.time_repeat = "once"
        self.time_operations = False
        self.assertion_failed = False
        self.place = (None, None)
        self.core = {
            "list": lambda args: tuple(args),
            "concat": lambda args: ''.join(expect(arg, "String", "concat") for arg in args),
            "to-string": lambda args: text_of(args[0]),
            "not": lambda args: not expect(args[0], "Bool", "not"),
            "=": self.equal,
            "+": lambda args: expect(args[0], "Int", "+") + expect(args[1], "Int", "+"),
            "-": lambda args: expect(args[0], "Int", "-") - expect(args[1], "Int", "-"),
            "<": lambda args: expect(args[0], "Int", "<") < expect(args[1], "Int", "<"),
            "echo": self.echo,
            "check": self.check,
            "assert": self.assertion,
            "list:length": lambda args: len(args[0]),
            "list:nth": self.nth,
            "list:take": lambda args: args[0][: self.count("list:take", args[1])],
            "list:drop": lambda args: args[0][self.count("list:drop", args[1]) :],
            "list:reduce": self.reduce,
        }

    # Output

    def emit(self, text):
        if not self.quiet:
            print(text, flush=True)

    def record(self, label, value):
        if self.quiet:
            return
        if '\n' in label:
            raise ScriptError(f"the record label {label!r} spans lines")
        if label in self.labels:
            raise ScriptError(f"the record label '{label}' is already printed; give each record its own label")
        self.labels.add(label)
        self.emit(f"{label}: {value}")

    def library(self, name):
        """A function running a call of the engine for the operation name: its output suppressed, timed as a
        record of name if :time-operations is on."""

        def call(work):
            with contextlib.redirect_stdout(DISCARD):
                tic = time.perf_counter()
                value = work()
                elapsed = time.perf_counter() - tic
            if self.time_operations and not self.quiet:
                label, count = name, 1
                while label in self.labels:
                    count += 1
                    label = f"{name}#{count}"
                self.record(label, repr(elapsed))
            return value

        return call

    # Core functions

    @staticmethod
    def equal(args):
        lhs, rhs = args
        if sort_of(lhs) in ("Automaton", "Function") or sort_of(rhs) in ("Automaton", "Function"):
            raise ScriptError("'=' compares Bool, Int, String and List values")
        return sort_of(lhs) == sort_of(rhs) and lhs == rhs

    def echo(self, args):
        self.emit(expect(args[0], "String", "echo"))
        return args[0]

    def check(self, args):
        verdict = expect(args[-1], "Bool", "check")
        if len(args) == 2:
            self.record(expect(args[0], "String", "check"), text_of(verdict))
        else:
            self.emit(text_of(verdict))
        return verdict

    def assertion(self, args):
        if not expect(args[0], "Bool", "assert"):
            self.assertion_failed = True
            if not self.quiet:
                line, column = self.place
                print(f"assertion failed at {line}:{column}", file=sys.stderr, flush=True)
        return args[0]

    @staticmethod
    def count(name, value):
        if expect(value, "Int", name) < 0:
            raise ScriptError(f"{name} needs a non-negative count")
        return value

    @staticmethod
    def nth(args):
        index = expect(args[1], "Int", "list:nth")
        if index < 0:
            raise ScriptError("list:nth needs a non-negative index")
        if index >= len(args[0]):
            raise ScriptError("list:nth index out of bounds")
        return args[0][index]

    def reduce(self, args):
        operation, values = args
        expect(operation, "Function", "list:reduce")
        if not values:
            raise ScriptError("list:reduce of an empty list")
        return fold(lambda a, b: self.apply(operation.name, [a, b]), values)

    # Evaluation

    def lookup(self, name):
        for scope in reversed(self.scopes):
            if name in scope:
                return scope[name]
        return Operation(name)

    def apply(self, name, args):
        fewest, most, sorts = SIGNATURES[name]
        if len(args) < fewest or (most is not None and len(args) > most):
            raise ScriptError(f"'{name}' does not take {len(args)} arguments")
        for index, arg in enumerate(args):
            sort = sorts[min(index, len(sorts) - 1)]
            if sort == 'a' and sort_of(arg) != "Automaton":
                raise ScriptError(f"'{name}' needs an automaton, not a {sort_of(arg)}")
            if sort == 'l' and sort_of(arg) != "List":
                raise ScriptError(f"'{name}' needs a List, not a {sort_of(arg)}")
        if name in self.core:
            return self.core[name](args)
        call = self.backend.calls[name]
        if call is None:
            return args[0]
        return call(self.library(name), args)

    def sequence(self, body):
        value = None
        for item in body:
            value = self.evaluate(item)
        return value

    def evaluate(self, node):
        if isinstance(node, Atom):
            return self.lookup(node.value) if node.kind == "name" else node.value
        head = node.items[0].value
        try:
            if head == "let":
                self.scopes.append({})
                try:
                    for binding in node.items[1].items:
                        self.scopes[-1][binding.items[0].value] = self.evaluate(binding.items[1])
                    return self.sequence(node.items[2:])
                finally:
                    self.scopes.pop()
            if head == "time":
                return self.time(node)
            args = [self.evaluate(item) for item in node.items[1:]]
            self.place = (node.line, node.column)
            return self.apply(head, args)
        except ScriptError as error:
            if error.line is None:
                error.line, error.column = node.line, node.column
            raise
        except MemoryError:
            raise
        except Exception as error:
            try:
                message = str(error) or type(error).__name__
            except Exception:
                # FAdo's DFAstateUnknown cannot format a tuple state name.
                message = repr(error)
            raise ScriptError(message, node.line, node.column) from error

    def time(self, node):
        label_node, body = node.items[1], node.items[2:]
        label = self.evaluate(label_node)
        if sort_of(label) != "String":
            raise ScriptError("the time label must be a String", label_node.line, label_node.column)
        if self.quiet:
            return self.sequence(body)
        if self.time_repeat == "auto":

            def again():
                self.quiet += 1
                try:
                    self.sequence(body)
                finally:
                    self.quiet -= 1

            value, seconds = time_auto(lambda: self.sequence(body), again)
        else:
            tic = time.perf_counter()
            value = self.sequence(body)
            seconds = time.perf_counter() - tic
        try:
            self.record(label, repr(seconds))
        except ScriptError as error:
            raise ScriptError(error.message, label_node.line, label_node.column)
        return value

    def option(self, keyword, value, form):
        if keyword == "time-repeat":
            if value not in ("once", "auto"):
                raise ScriptError(":time-repeat is \"once\" or \"auto\"", form.line, form.column)
            self.time_repeat = value
        elif keyword == "time-operations":
            if sort_of(value) != "Bool":
                raise ScriptError(":time-operations is true or false", form.line, form.column)
            self.time_operations = value

    def parameter(self, parameter):
        if parameter.name in self.parameters:
            text = self.parameters[parameter.name]
            if parameter.sort == "Int":
                if not text.strip().lstrip('-').isdigit():
                    raise ScriptError(
                        f"--param {parameter.name}: '{text}' is not an Int", parameter.node.line, parameter.node.column
                    )
                value = int(text)
            elif parameter.sort == "Bool":
                if text not in ("true", "false"):
                    raise ScriptError(
                        f"--param {parameter.name}: '{text}' is not a Bool", parameter.node.line, parameter.node.column
                    )
                value = text == "true"
            else:
                value = text
        elif parameter.default is not None:
            value = self.evaluate(parameter.default)
            if sort_of(value) != parameter.sort:
                raise ScriptError(
                    f"the default of '{parameter.name}' is not a {parameter.sort}",
                    parameter.node.line,
                    parameter.node.column,
                )
        else:
            raise ScriptError(
                f"no value for parameter '{parameter.name}'; give it with --param={parameter.name}=VALUE",
                parameter.node.line,
                parameter.node.column,
            )
        self.scopes[0][parameter.name] = value

    def load(self, declarations, files):
        if not declarations:
            if files:
                raise ScriptError(f"the script declares no inputs, but {len(files)} are given")
            return
        if not files:
            raise ScriptError("the script declares inputs, but none are given")
        automata = self.backend.load(files)
        remaining = list(automata)
        for declaration in declarations:
            if declaration.variadic:
                value, remaining = tuple(remaining), []
            elif not remaining:
                raise ScriptError(
                    f"no input for '{declaration.name}': the inputs hold {len(automata)} automata",
                    declaration.node.line,
                    declaration.node.column,
                )
            else:
                value = remaining.pop(0)
            self.scopes[0][declaration.name] = value
        if remaining:
            raise ScriptError(
                f"{len(remaining)} of the {len(automata)} automata of the inputs are not taken by a declaration"
            )

    def run(self, program, files):
        declarations = [form[1] for form in program if form[0] == "input"]
        loaded = False
        for form in program:
            kind = form[0]
            if kind == "option":
                self.option(form[1], self.evaluate(form[2]), form[3])
                continue
            if kind == "param":
                self.parameter(form[1])
                continue
            if kind == "input":
                continue
            if not loaded:
                self.load(declarations, files)
                loaded = True
            if kind == "exit":
                return
            if kind == "define":
                self.scopes[0][form[1]] = self.evaluate(form[2])
            else:
                self.evaluate(form[1])
        if not loaded:
            self.load(declarations, files)


def parse_arguments(arguments):
    """The --param=NAME=VALUE parameters and the input files of the command line."""
    parameters, files = {}, []
    for argument in arguments:
        if argument.startswith("--param="):
            name, equals, value = argument[len("--param=") :].partition('=')
            if not name or not equals:
                raise ScriptError(f"{argument}: give a parameter as --param=NAME=VALUE")
            if name in parameters:
                raise ScriptError(f"--param {name} is given twice")
            parameters[name] = value
        elif argument.startswith("--"):
            raise ScriptError(f"unknown option {argument}")
        else:
            files.append(argument)
    return parameters, files


def backend_of(engine):
    import pyinterpret.engines.base as engine_base

    return NftBackend(engine) if isinstance(engine, engine_base.NftEngine) else NfaBackend(engine)


def main(engine, program, arguments):
    """Runs the script program on engine, an engine_base.Engine or NftEngine, with the command-line arguments
    arguments; returns the exit status."""
    interpreter = None
    try:
        parameters, files = parse_arguments(arguments)
        backend = backend_of(engine)
        operations = CORE | {name for name, call in backend.calls.items()}
        script = read_script(program, operations, backend.input_sorts)
        check_parameters(script, parameters)
        interpreter = Interpreter(backend, parameters)
        interpreter.run(script, files)
    except MemoryError:
        raise
    except SystemExit:
        # An engine that gives up with utils.die() has printed why.
        return 2
    except Exception as error:
        try:
            message = str(error)
        except Exception:
            message = repr(error)
        print(f"error: {message}", file=sys.stderr, flush=True)
        return 2
    return 1 if interpreter.assertion_failed else 0
