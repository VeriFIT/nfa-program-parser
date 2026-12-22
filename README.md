# Requirements

  1. `libmata` installed using `sudo make install` (see [Mata homepage](https://github.com/VeriFIT/mata))

Alternatively, `nix develop` drops you into a shell with `libmata`, OpenFst,
foma and the Python dependencies already available, and `nix build` / `nix run`
produce the C++ and Python interpreters directly (see `flake.nix`).

# Comparing transducer sizes

The NFT interpreters' `.emp` runs report each library's native `states` and
`transitions`. Run with `--pair-size=yes` to also report `level0_states` and
`pair_edges` for each `is_empty` check. A Mata edge counts once per two-step
path through an intermediate state, or once for a direct level-0 jump. A
one-level language counts as an identity transducer. OpenFst, foma and FAdo
already store one arc per pair transition. These are structural counts, not
counts of distinct accepted pairs; parallel paths and ε are counted, and
symbolic labels are not expanded. Collect these metrics separately from timing
and memory runs: counting has a cost outside the operation timer.

# Mata Script

Every C++ interpreter runs a program whose name ends in `.matasc` as Mata Script, the script language of mata's
CLI (`docs/src/script-language.md` of [mata](https://github.com/VeriFIT/mata)), and any other program as `.emp`.
The command line stays the same, with `--param=NAME=VALUE` options for the script's parameters:

```console
$ mata-nft-emp-interpreter compose.matasc --param=rounds=2 pair.mata
```

An interpreter runs the portable subset of the language on its library (`src/cpp/interpreter/matasc.h`). The
script is checked as a whole before any input is loaded: a form outside the subset, an operation the library does
not have, an unknown name, or a parameter without a value exits with 2 and `error: <line>:<column>: <message>`.

- **Forms:** the header `(mata-script "0.1.x" [:requires (…)] [:profile core])`; `(set-option :time-repeat
  "once"|"auto")`, `(set-option :time-operations true|false)`, and `set-option :alphabet` and `set-info`, which are
  ignored; `declare-input`, `declare-inputs` and `declare-param`; `(define name [Sort] value)`; `check`, `assert`,
  `echo`, `time`, `let`, `->` and `(exit)`. No functions, lambdas, conditionals, loops, `print` or `none`.
- **Values:** automata, `Bool`, `Int`, `String` and lists; `concat`, `to-string`, `not`, `=`, `+`, `-`, `<`, `list`,
  `list:reduce`, `list:nth`, `list:length`, `list:take` and `list:drop`. An operation or a function is passed to
  `list:reduce` by its name.
- **Operations,** each the function of the interpreter's `Instance` (the `.emp` interpreters) or `NftInstance`
  (the NFT interpreters) of the same meaning; one the library lacks is rejected:

  | Operation                                                | `Instance`                     | `NftInstance`       |
  | -------------------------------------------------------- | ------------------------------ | ------------------- |
  | `nfa:intersection`                                       | `intersection`                 |                     |
  | `nfa:union-nondeterministic`, `nfa:concatenate`          | `uni`, `concat`                | `uni`, `concat`     |
  | `nfa:complement`, `nfa:determinize`, `nfa:minimize`      | `complement`, …                |                     |
  | `nfa:language-empty?`                                    | `is_empty`                     | `is_empty`          |
  | `nfa:included?`, `nfa:equivalent?`                       | `is_included`, both ways       |                     |
  | `nfa:trim`, `nfa:number-of-states`, `-transitions`       |                                | `trim`, `size`      |
  | `nft:compose`                                            |                                | `compose`           |
  | `nft:apply` transducer language                          |                                | `image`             |
  | `nft:project-to` / `nft:project-out` with `(list 0)` or `(list 1)` |                      | `domain`, `range`   |
  | `nft:invert-levels`, `nft:trim`                          |                                | `invert`, `trim`    |
  | `nft:union-nondeterministic`, `nft:concatenate`          |                                | `uni`, `concat`     |
  | `nft:language-empty?`, `nft:number-of-states`, `-transitions` |                           | `is_empty`, `size`  |
  | `nft:to-nfa`                                             |                                | no call             |

  The operations of two automata or more (`intersection`, `union-nondeterministic`, `concatenate`, `compose`) fold
  from the left.

Inputs are positional: each `declare-input` takes the next automaton of the files, `declare-inputs` the rest. The
NFT interpreters read every section of a file, so a file of two sections feeds two declarations; the others read
one automaton per file. All of them are loaded, by the interpreter's loader with its usual records
(`mataparsing`, …), before the first other form runs, and an automaton left over is an error.

**Output.** `(check "label" e)` prints `label: true|false`, `(check e)` prints `true|false`, `echo` prints its
string. `(time label e…)` prints `label: <seconds>`, in the format of `bench::measure()`; with `:time-repeat "auto"`,
a body that took less than 10 ms is evaluated again, its output suppressed, as `bench::measure_auto()` repeats a
call, and the time is the median per evaluation (a nested `time` is then evaluated once, and its repetitions in the
first evaluation are not counted in the enclosing one). `:time-operations true` prints a record for every operation,
labelled by its name, `#2`, `#3`, … on repetition, and `parsing` for the loading. A label printed twice by `time` or
`check` is an error. The library's own output to `std::cout` (the records of the `.emp` interpreters) is suppressed
during every operation. The exit status is 0, 1 when an `assert` failed (reported on standard error), and 2 on an
error; running out of memory aborts, as with `.emp` programs.

**Deviations** from mata's CLI: parameters are given as `--param=NAME=VALUE` only, inputs by position only (no
`--input NAME=…`, no `$1`); an unknown hint (`:algorithm …`) is ignored with a warning; `nft:to-nfa` makes no call,
because a library's language is its transducer type; `nfa:equivalent?` is two inclusion checks; `to-string` and `=`
reject automata; times are printed with 9 significant digits rather than 6 fractional ones.

The tests run scripts on the interpreters on mata, and on OpenFst and foma when they are built: `cmake -DBUILD_TESTING=ON`
(with `-DOPENFST_INTERPRETER=ON -DFOMA_INTERPRETER=ON`) and `ctest` in the build directory. `nix flake check` builds every
interpreter and runs the tests.

# Mata Script in the Python interpreter

`pyinterpret <Engine> program.matasc [--param=NAME=VALUE…] <file.mata>…` runs a
Mata Script program (`.matasc`, mata's own script language) instead of an
`.emp` one; the extension decides. It implements the portable subset of the
language (inputs, `define`, `let`, `->`, `check`, `assert`, `echo`, `time`
with `:time-repeat "once"`/`"auto"`, `:time-operations`, the `list:` and core
functions) on the NFA engines (`MataEngine`, `FadoEngine`, `AutomataLibEngine`)
and the transducer engine (`FadoNftEngine`), and rejects anything else, or an
operation the engine lacks, with exit status 2 before loading an automaton.
The engines' own records are suppressed; the loader's stay. Exit status: 0, 1
if an `assert` failed, 2 on an error.

`python -m pyinterpret.to_emp program.matasc > program.emp` (or
`matasc-to-emp`) translates the straight-line part of the subset to `.emp`,
for interpreters that read `.emp` only: automata are named `aut1`, `aut2`, …,
a `declare-inputs` list reduced by intersection, union or composition becomes
`load_automata` with `interall`/`unionall`/`composeall`, and a `check` of an
emptiness or an inclusion becomes `is_empty`/`incl`. `time`, labels, `echo`
and `number-of-*` go away, since an `.emp` interpreter prints `operation` and
`result` itself: the `operation` of a translated run therefore also covers the
final emptiness or inclusion check. Anything else exits with status 2.

Tests: `python -m unittest discover --start-directory tests --top-level-directory .`
in `src/python`, with mata's bindings (and FAdo for its engines) importable.
