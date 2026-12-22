import sys
import os
import re
import importlib
from enum import Enum
import pyinterpret.engines.base as engine_base
from pyinterpret.utils import timed, die, measure_auto, report

# Engines are imported on demand, so that only the selected engine's library has to be installed.
ENGINE_MODULES = {
    "MataEngine": "pyinterpret.engines.mata_engine",
    "FadoEngine": "pyinterpret.engines.fado_engine",
    "AutomataLibEngine": "pyinterpret.engines.automatalib_engine",
    "FadoNftEngine": "pyinterpret.engines.fado_nft_engine",
}

import libmata.parser as mata_parser
import libmata.alphabets as alph


class Operation(Enum):
    Intersection = 1
    Union = 2
    Complement = 3
    Emptiness = 4
    Inclusion = 5
    NaryIntersection = 6
    Concatenation = 7
    NaryUnion = 8
    Determinize = 9
    Minimize = 10


def load_program(src, automata_src):
    if not os.path.exists(src):
        die(f"error: {src} does not exist")
    with open(src, 'r') as src_handle:
        lines = src_handle.read().split('\n')
    # '#' starts a comment line, as in the C++ interpreters.
    lines = [l.strip() for l in lines if l.strip() and not l.strip().startswith('#')]
    program, automata = [], []
    for inst in [l.replace('(', '').replace(')', '').replace('=', '').split() for l in lines]:
        if 'load_automaton' in inst:
            assert len(inst) == 2
            automata.append(inst[1])
        elif 'load_automata' in inst:
            assert len(automata) == 0 and "Unsupported (Either load automata explicitly or call load_automata alone)"
            automata.extend([f"aut{i}" for i in range(1, len(automata_src) + 1)])
        elif 'unionall' in inst:
            program.append((Operation.NaryUnion, inst[0]))
        elif 'interall' in inst:
            program.append((Operation.NaryIntersection, inst[0]))
        elif 'inter' in inst:
            program.append((Operation.Intersection, inst[0], inst[2:]))
        elif 'union' in inst:
            program.append((Operation.Union, inst[0], inst[2:]))
        elif 'concat' in inst:
            program.append((Operation.Concatenation, inst[0], inst[2:]))
        elif 'compl' in inst:
            program.append((Operation.Complement, inst[0], inst[2]))
        elif 'is_empty' in inst:
            program.append((Operation.Emptiness, inst[1]))
        elif 'determinize' in inst:
            program.append((Operation.Determinize, inst[0], inst[2]))
        elif 'minimize' in inst:
            program.append((Operation.Minimize, inst[0], inst[2]))
        elif 'incl' in inst:
            program.append((Operation.Inclusion, inst[1], inst[2]))
        else:
            die(f"{' '.join(inst)} is not supported")

    return automata, program


@timed(timer='interpretation')
def interpret_program(engine, program, automata_db, alphabet):
    for inst in program:
        if inst[0] == Operation.Union:
            assert len(inst[2]) == 2 and "Only binary union is currently supported"
            automata_db[inst[1]] = engine.trim(engine.union(automata_db[inst[2][0]], automata_db[inst[2][1]]))
        elif inst[0] == Operation.Intersection:
            if len(inst[2]) == 2:
                automata_db[inst[1]] = engine.trim(
                    engine.intersection(automata_db[inst[2][0]], automata_db[inst[2][1]])
                )
            else:
                automata_db[inst[1]] = engine.trim(engine.intersection_all([automata_db[aut] for aut in inst[2]]))
        elif inst[0] == Operation.Concatenation:
            assert len(inst[2]) == 2 and "Only binary concatenation is currently supported"
            automata_db[inst[1]] = engine.trim(engine.concat(automata_db[inst[2][0]], automata_db[inst[2][1]]))
        elif inst[0] == Operation.Complement:
            automata_db[inst[1]] = engine.trim(engine.complement(automata_db[inst[2]], alphabet))
        elif inst[0] == Operation.NaryIntersection:
            automata_db[inst[1]] = engine.trim(engine.intersection_all(list(automata_db.values())))
        elif inst[0] == Operation.NaryUnion:
            automata_db[inst[1]] = engine.trim(engine.union_all(list(automata_db.values())))
        elif inst[0] == Operation.Inclusion:
            result = engine.inclusion(automata_db[inst[1]], automata_db[inst[2]])
            print(f"result: {'true' if result else 'false'}")
        elif inst[0] == Operation.Emptiness:
            result = engine.is_empty(automata_db[inst[1]])
            print(f"result: {'true' if result else 'false'}")
        elif inst[0] == Operation.Determinize:
            automata_db[inst[1]] = engine.determinize(automata_db[inst[2]])
        elif inst[0] == Operation.Minimize:
            automata_db[inst[1]] = engine.minimize(automata_db[inst[2]])
        else:
            die(f"unsupported operation {inst[0]}")


@timed(timer="construction")
def load_automata_db(automata_tokens, automata_sources):
    if len(automata_tokens) > len(automata_sources):
        die(f"not enough automata sources: {len(automata_tokens)} (need) vs {len(automata_sources)} (got)")
    alphabet = alph.OnTheFlyAlphabet()
    mata_automata = mata_parser.from_mata(automata_sources, alphabet)
    return alphabet, {key: aut for (key, aut) in zip(automata_tokens, mata_automata)}


# The operations of NFT programs, as src/cpp/interpreter/nft_interpreter.h runs them, and the metric each is
# timed as.
NFT_OPERATIONS = {
    "compose": "compose",
    "composeall": "compose",
    "image": "image",
    "preimage": "preimage",
    "domain": "domain",
    "range": "range",
    "invert": "invert",
    "trim": "trim",
    "union": "uni",
    "concat": "concat",
    "inter": "inter",
    "revert": "revert",
    "determinize": "determinize",
    "minimize": "minimize",
}


def load_nft_program(src):
    """(operation, result, params) of every statement of src, as parse_program() of src/cpp/interpreter/parser.h
    reads them."""
    with open(src, 'r') as src_handle:
        lines = src_handle.read().split('\n')
    program = []
    for line in lines:
        tokens = line.replace('(', '').replace(')', '').split()
        if not tokens or tokens[0].startswith('#'):
            continue
        op_at = 2 if len(tokens) > 1 and tokens[1] == '=' else 0
        if op_at >= len(tokens):
            raise RuntimeError(f"no operation after '=' in: {line}")
        operation, params = tokens[op_at], tokens[op_at + 1 :]
        if operation not in NFT_OPERATIONS and operation not in ("load_automaton", "load_automata", "is_empty"):
            raise RuntimeError(f"operation '{operation}' is not supported by this interpreter")
        result = tokens[0] if op_at == 2 else None
        if operation == "load_automaton" and params:
            result, params = params[0], []
        program.append((operation, result, params))
    return program


def run_nft(engine, program_src, files):
    """Runs the NFT program program_src on engine, an engine_base.NftEngine, and the '.mata' files files, as
    nft_interpreter_main() of src/cpp/interpreter/nft_interpreter.h does. The one option is '--dump=FILE', which
    writes every automaton is_empty checks to FILE (engine.write). With --pair-size=yes, also reports the size in
    the form of a transducer of pairs."""
    dump = None
    pair_size = "no"
    for arg in files:
        if arg.startswith("--dump="):
            dump = arg[len("--dump=") :]
        elif arg.startswith("--pair-size="):
            pair_size = arg[len("--pair-size=") :]
        elif arg.startswith("--"):
            raise RuntimeError(f"unknown option {arg}")
    if pair_size not in ("yes", "no"):
        raise ValueError("--pair-size must be 'yes' or 'no'")
    files = [arg for arg in files if not arg.startswith("--")]
    if not os.path.exists(program_src):
        raise RuntimeError(f"could not open file {program_src}")
    program = load_nft_program(program_src)
    loaded = engine.load(files)
    if len(loaded) < len(files):
        raise RuntimeError(f"loaded {len(loaded)} automata from {len(files)} files")

    table, every, loaded_next = {}, [], 0
    dump_out = open(dump, "w") if dump else None

    def operand(operation, params, index):
        if index >= len(params):
            raise RuntimeError(f"'{operation}' lacks an operand")
        if params[index] not in table:
            raise RuntimeError(f"'{operation}': unknown automaton '{params[index]}'")
        return table[params[index]]

    def fold(op, operands):
        if len(operands) < 2:
            raise RuntimeError("folding fewer than two operands")
        result = op(operands[0], operands[1])
        for aut in operands[2:]:
            result = op(result, aut)
        return result

    for operation, result, params in program:
        if operation == "load_automaton":
            if loaded_next == len(loaded):
                raise RuntimeError(f"the program loads more than the {len(loaded)} automata of its inputs")
            table[result] = loaded[loaded_next]
            loaded_next += 1
        elif operation == "load_automata":
            every = loaded
        elif operation == "is_empty":
            aut = operand(operation, params, 0)
            empty = measure_auto("emptiness_check", lambda: engine.is_empty(aut))
            states, transitions = engine.size(aut)
            report("states", states)
            report("transitions", transitions)
            if pair_size == "yes":
                report("level0_states", states)
                report("pair_edges", transitions)
            report("result", bool(empty))
            if dump_out is not None:
                engine.write(aut, dump_out)
        else:
            if result is None:
                raise RuntimeError(f"the result of '{operation}' is not bound to a variable")
            if operation == "composeall":
                call = lambda: fold(engine.compose, every)
            elif operation in ("compose", "union", "concat", "inter"):
                op = {
                    "compose": engine.compose,
                    "union": engine.union,
                    "concat": engine.concat,
                    "inter": engine.inter,
                }[operation]
                operands = [operand(operation, params, i) for i in range(len(params))]
                call = lambda: fold(op, operands)
            elif operation in ("image", "preimage"):
                op = getattr(engine, operation)
                first, second = operand(operation, params, 0), operand(operation, params, 1)
                call = lambda: op(first, second)
            else:
                op = getattr(engine, operation)
                aut = operand(operation, params, 0)
                call = lambda: op(aut)
            table[result] = measure_auto(NFT_OPERATIONS[operation], call)
    if dump_out is not None:
        dump_out.close()


def launch():
    if len(sys.argv) < 3:
        die(
            f"usage: python3 interpreter.py <ENGINE> <PROGRAM.emp|PROGRAM.matasc> [--param=NAME=VALUE...] "
            "[AUT1.mata, ..., AUTn.mata]"
        )
    engine_name, program_src, automata_src = sys.argv[1], sys.argv[2], sys.argv[3:]

    # Imported before the 'overall' timer starts, as the eager imports used to be.
    if engine_name in ENGINE_MODULES:
        importlib.import_module(ENGINE_MODULES[engine_name])
    engine_class = engine_base.EngineMeta.registry.get(engine_name)
    if program_src.endswith(".matasc"):
        if engine_class is None:
            die(f"{engine_name} does not exist")
        from pyinterpret import matasc

        sys.exit(matasc.main(engine_class(), program_src, automata_src))
    if engine_class is not None and issubclass(engine_class, engine_base.NftEngine):
        try:
            run_nft(engine_class(), program_src, automata_src)
        except MemoryError:
            raise
        except Exception as error:
            try:
                message = str(error)
            except Exception:
                # FAdo's DFAstateUnknown cannot format a tuple state name.
                message = repr(error)
            # Exit 2 on an error, as the C++ NFT interpreters do.
            print(f"error: {message}", file=sys.stderr)
            sys.exit(2)
        return
    run(engine_name, program_src, automata_src)


@timed(timer="overall")
def run(engine_name, program_src, automata_src):
    engine = engine_base.Engine.get_engine(engine_name)

    automata_tokens, program = load_program(program_src, automata_src)
    alphabet, db = load_automata_db(automata_tokens, automata_src)
    db = engine.convert_db(db, alphabet)
    if not db:
        die("automata db was not properly loaded")
    interpret_program(engine, program, db, alphabet)


if __name__ == "__main__":
    launch()
