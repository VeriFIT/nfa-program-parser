// The interpreter of '.emp' programs on transducers of two tapes (input and
// output) and on the languages their operations give, the same program run on
// every library.
//
//   load_automaton <var>    the next automaton of the inputs; a '.mata' file
//                           holds one per section
//   load_automata           binds every input
//   <var> = compose a b...  the output of a read as the input of b, folded
//   <var> = composeall      compose over every input, in order
//   <var> = image l t       the image of the language l under t
//   <var> = preimage t l    the preimage of the language l under t
//   <var> = domain t        the language of the input tape
//   <var> = range t         the language of the output tape
//   <var> = invert t        the tapes swapped
//   <var> = trim t          without the states on no accepting run
//   <var> = union a b...    the union, folded
//   <var> = concat a b...   the concatenation, folded
//   <var> = inter a b...    the intersection, folded, trimmed
//   <var> = revert a        the pairs in reverse order, each pair's tapes
//                           swapped (mata's reversal of the flattened word)
//   <var> = determinize a   deterministic, the pairs read as letters
//   <var> = minimize a      the minimal deterministic one of the same language
//   is_empty a              prints 'result: true|false' and the size of a
//
// inter, determinize and minimize work on the language of sequences of pairs:
// two arcs match only when both their tapes read the same symbol, and a pair
// of epsilons is an ordinary letter, not an arc to skip. A library whose
// transducers cannot intersect (OpenFst's Intersect takes acceptors) encodes
// every arc's pair of labels into one label, runs the acceptor operation and
// decodes. revert keeps the pairs whole: it is NOT OpenFst's Reverse alone,
// which would keep each pair's input on the input tape.
//
// '--dump=FILE' writes every automaton is_empty checks to FILE, in order, as
// an '@NFT-explicit' section of two levels (a language as its identity), so
// that the results of the libraries can be checked for equivalence.
//
// A language operand is given as its identity transducer, as the benchmarks
// write them; a library may keep the language of an image or a projection in
// whatever form it has for languages. The interpreter times every operation
// itself, as the name of the operation and as 'operation', with
// bench::measure_auto(): most operations on these transducers take less than
// a millisecond, which one timed call cannot measure. A library that sets
// NftInstance::compose_all composes the operands of compose and composeall at
// once instead of folding compose; compose copies its operands into a vector
// first, untimed.
//
// Every is_empty also prints 'answer': the time of every operation timed so
// far, as printed, plus this emptiness check, so that a library that defers
// its work to the emptiness check (a lazy composition) compares with one that
// does it eagerly. A program of several checks prints it once each, and
// pycobench sums them.
#ifndef NFT_INTERPRETER_H
#define NFT_INTERPRETER_H

#include <cstddef>
#include <exception>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "../utils/args.hh"
#include "../utils/bench.hh"
#include "matasc.h"
#include "parser.h"

template <typename T> struct NftInstance {
  /// Every automaton of every file, in order; a file may hold several. The
  /// tool times its parsing and construction.
  std::function<std::vector<T>(const std::vector<std::string> &files)> load;
  /// {(u, w) | (u, v) in lhs, (v, w) in rhs}.
  std::function<T(const T &lhs, const T &rhs)> compose;
  /// When set, COMPOSEALL and COMPOSE run this on all operands at once instead
  /// of folding `compose`.
  std::function<T(std::span<const T> operands)> compose_all;
  std::function<T(const T &language, const T &transducer)> image;
  std::function<T(const T &transducer, const T &language)> preimage;
  std::function<T(const T &)> domain;
  std::function<T(const T &)> range;
  std::function<T(const T &)> invert;
  std::function<T(const T &)> trim;
  std::function<T(const T &, const T &)> uni;
  std::function<T(const T &, const T &)> concat;
  std::function<T(const T &, const T &)> intersection;
  std::function<T(const T &)> revert;
  std::function<T(const T &)> determinize;
  std::function<T(const T &)> minimize;
  std::function<bool(const T &)> is_empty;
  /// The states and transitions of @p aut in the library's representation.
  std::function<std::pair<size_t, size_t>(const T &aut)> size;
  /// Comparable size for a library whose arcs do not already read both tapes.
  std::function<std::pair<size_t, size_t>(const T &aut)> pair_size;
  /// Writes @p aut as an '@NFT-explicit' section of two levels, in mata's
  /// symbols (bench::write_mata_section()); needed by '--dump' only.
  std::function<void(const T &aut, std::ostream &out)> write;
};

/// The library of a Mata Script run on @p instance: a language is the
/// library's transducer type, as in the '.emp' programs.
template <typename T>
matasc::Library<T> script_library(const NftInstance<T> &instance) {
  matasc::Library<T> library{};
  library.load = instance.load;
  library.transducers = true;
  library.uni = instance.uni;
  library.concat = instance.concat;
  library.compose = instance.compose;
  library.trim = instance.trim;
  library.domain = instance.domain;
  library.range = instance.range;
  library.invert = instance.invert;
  library.is_empty = instance.is_empty;
  library.image = instance.image;
  library.size = instance.size;
  return library;
}

template <typename T> class NftInterpreter {
public:
  NftInterpreter(NftInstance<T> instance, std::vector<std::string> files,
                 const std::string &dump, bool report_pair_size = false)
      : instance_(std::move(instance)), files_(std::move(files)),
        report_pair_size_(report_pair_size) {
    if (!dump.empty()) {
      if (!instance_.write) {
        throw std::runtime_error("--dump is not supported by this interpreter");
      }
      dump_.open(dump);
      if (!dump_) {
        throw std::runtime_error("could not open file " + dump);
      }
    }
  }

  void run_program(std::ifstream &input) {
    const std::vector<SSA_Call> program{parse_program(input)};
    // An operation the library lacks fails the run before anything is timed.
    for (const SSA_Call &call : program) {
      if (!supports(call.operation)) {
        throw std::runtime_error("operation '" + op_name(call.operation) +
                                 "' is not supported by this interpreter");
      }
    }

    const std::vector<T> loaded{instance_.load(files_)};
    if (loaded.size() < files_.size()) {
      throw std::runtime_error("loaded " + std::to_string(loaded.size()) +
                               " automata from " +
                               std::to_string(files_.size()) + " files");
    }
    size_t next{0};
    for (const SSA_Call &call : program) {
      switch (call.operation) {
      case LOAD_CMD:
        if (next == loaded.size()) {
          throw std::runtime_error("the program loads more than the " +
                                   std::to_string(loaded.size()) +
                                   " automata of its inputs");
        }
        table_[call.result.value()] = loaded[next++];
        break;
      case LOAD_ALL:
        all_ = loaded;
        break;
      case EMPTINESS_CHECK: {
        const T &aut{operand(call, 0)};
        // Not an operation: 'operation' keeps its meaning, 'answer' adds it.
        const bool empty{bench::measure_auto(
            "emptiness_check", [&] { return instance_.is_empty(aut); }, false,
            &timed_)};
        bench::detail::print_seconds("answer", timed_);
        const auto size = instance_.size(aut);
        const auto [states, transitions] = size;
        bench::report("states", states);
        bench::report("transitions", transitions);
        if (report_pair_size_) {
          const auto [level0_states, pair_edges] =
              instance_.pair_size ? instance_.pair_size(aut) : size;
          bench::report("level0_states", level0_states);
          bench::report("pair_edges", pair_edges);
        }
        bench::report("result", empty);
        if (dump_.is_open()) {
          instance_.write(aut, dump_);
        }
        break;
      }
      default:
        table_[result_of(call)] = run(call);
      }
    }
  }

private:
  NftInstance<T> instance_;
  std::vector<std::string> files_;
  std::map<std::string, T> table_{};
  std::vector<T> all_{};
  std::ofstream dump_{};
  bool report_pair_size_;
  /// The time of every operation timed so far, for 'answer'.
  bench::Seconds timed_{0};

  static std::string op_name(OPERATION op) {
    for (const auto &[name, value] : STR_OP) {
      if (value == op) {
        return name;
      }
    }
    return std::to_string(op);
  }

  bool supports(OPERATION op) const {
    switch (op) {
    case LOAD_CMD:
    case LOAD_ALL:
      return static_cast<bool>(instance_.load);
    case COMPOSE:
    case COMPOSEALL:
      return instance_.compose || instance_.compose_all;
    case IMAGE:
      return static_cast<bool>(instance_.image);
    case PREIMAGE:
      return static_cast<bool>(instance_.preimage);
    case PROJECT_DOMAIN:
      return static_cast<bool>(instance_.domain);
    case PROJECT_RANGE:
      return static_cast<bool>(instance_.range);
    case INVERT:
      return static_cast<bool>(instance_.invert);
    case TRIM:
      return static_cast<bool>(instance_.trim);
    case UNION:
      return static_cast<bool>(instance_.uni);
    case CONCAT:
      return static_cast<bool>(instance_.concat);
    case INTERSECTION:
      return static_cast<bool>(instance_.intersection);
    case REVERT:
      return static_cast<bool>(instance_.revert);
    case DETERMINIZE:
      return static_cast<bool>(instance_.determinize);
    case MINIMIZE:
      return static_cast<bool>(instance_.minimize);
    case EMPTINESS_CHECK:
      return instance_.is_empty && instance_.size;
    default:
      return false;
    }
  }

  static const std::string &result_of(const SSA_Call &call) {
    if (!call.result) {
      throw std::runtime_error("the result of '" + op_name(call.operation) +
                               "' is not bound to a variable");
    }
    return *call.result;
  }

  const T &operand(const SSA_Call &call, size_t index) const {
    if (index >= call.params.size()) {
      throw std::runtime_error("'" + op_name(call.operation) +
                               "' lacks an operand");
    }
    return table_.at(call.params[index]);
  }

  /// @p op folded from the left over @p operands, of which there is one at
  /// least.
  T fold(const std::function<T(const T &, const T &)> &op,
         const std::vector<const T *> &operands) const {
    if (operands.size() < 2) {
      throw std::runtime_error("folding fewer than two operands");
    }
    T result{op(*operands[0], *operands[1])};
    for (size_t i{2}; i < operands.size(); ++i) {
      result = op(result, *operands[i]);
    }
    return result;
  }

  std::vector<const T *> operands(const SSA_Call &call) const {
    std::vector<const T *> result{};
    for (size_t i{0}; i < call.params.size(); ++i) {
      result.push_back(&operand(call, i));
    }
    return result;
  }

  template <typename F>
  std::invoke_result_t<F &> timed(std::string_view name, F &&f) {
    return bench::measure_auto(name, std::forward<F>(f), true, &timed_);
  }

  T compose_all(std::span<const T> operands) {
    if (operands.size() < 2) {
      throw std::runtime_error("composing fewer than two operands");
    }
    return timed("compose", [&] { return instance_.compose_all(operands); });
  }

  T run(const SSA_Call &call) {
    switch (call.operation) {
    case COMPOSE: {
      if (instance_.compose_all) {
        std::vector<T> args{};
        for (size_t i{0}; i < call.params.size(); ++i) {
          args.push_back(operand(call, i));
        }
        return compose_all(args);
      }
      const std::vector<const T *> args{operands(call)};
      return timed("compose", [&] { return fold(instance_.compose, args); });
    }
    case COMPOSEALL: {
      if (instance_.compose_all) {
        return compose_all(all_);
      }
      std::vector<const T *> args{};
      for (const T &aut : all_) {
        args.push_back(&aut);
      }
      return timed("compose", [&] { return fold(instance_.compose, args); });
    }
    case UNION: {
      const std::vector<const T *> args{operands(call)};
      return timed("uni", [&] { return fold(instance_.uni, args); });
    }
    case CONCAT: {
      const std::vector<const T *> args{operands(call)};
      return timed("concat", [&] { return fold(instance_.concat, args); });
    }
    case IMAGE: {
      const T &language{operand(call, 0)};
      const T &transducer{operand(call, 1)};
      return timed("image",
                   [&] { return instance_.image(language, transducer); });
    }
    case PREIMAGE: {
      const T &transducer{operand(call, 0)};
      const T &language{operand(call, 1)};
      return timed("preimage",
                   [&] { return instance_.preimage(transducer, language); });
    }
    case PROJECT_DOMAIN: {
      const T &aut{operand(call, 0)};
      return timed("domain", [&] { return instance_.domain(aut); });
    }
    case PROJECT_RANGE: {
      const T &aut{operand(call, 0)};
      return timed("range", [&] { return instance_.range(aut); });
    }
    case INVERT: {
      const T &aut{operand(call, 0)};
      return timed("invert", [&] { return instance_.invert(aut); });
    }
    case TRIM: {
      const T &aut{operand(call, 0)};
      return timed("trim", [&] { return instance_.trim(aut); });
    }
    case INTERSECTION: {
      const std::vector<const T *> args{operands(call)};
      return timed("inter", [&] { return fold(instance_.intersection, args); });
    }
    case REVERT: {
      const T &aut{operand(call, 0)};
      return timed("revert", [&] { return instance_.revert(aut); });
    }
    case DETERMINIZE: {
      const T &aut{operand(call, 0)};
      return timed("determinize", [&] { return instance_.determinize(aut); });
    }
    case MINIMIZE: {
      const T &aut{operand(call, 0)};
      return timed("minimize", [&] { return instance_.minimize(aut); });
    }
    default:
      throw std::runtime_error("operation '" + op_name(call.operation) +
                               "' cannot be run");
    }
  }
};

/// The main() of an NFT interpreter: 'program.emp [--<option>=<value>]...
/// file...', or 'program.matasc' with '--param=NAME=VALUE' options too. @p make
/// builds the tool's instance, reading its options from the given Args. An
/// error exits with 2; running out of memory is left to abort, as a memout.
template <typename T>
int nft_interpreter_main(
    int argc, char **argv,
    const std::function<NftInstance<T>(bench::Args &)> &make) {
  if (argc < 2 || std::string{argv[1]} == "-h" ||
      std::string{argv[1]} == "--help") {
    std::cerr << "usage: " << argv[0]
              << " program.emp|program.matasc [--<option>=<value>]... "
                 "[--param=NAME=VALUE]... aut.mata..."
              << std::endl;
    return argc < 2 ? 2 : 0;
  }
  try {
    // Args reads the options after its first argument, here the program.
    bench::Args args{argc - 1, argv + 1};
    NftInstance<T> instance{make(args)};
    const std::string dump{args.option("dump", "")};
    if (matasc::is_script(argv[1])) {
      if (!dump.empty()) {
        throw std::runtime_error("--dump is for '.emp' programs only");
      }
      const std::map<std::string, std::string> params{
          matasc::parse_params(args.values("param"))};
      args.done();
      return matasc::run_file(argv[1], script_library(instance), args.files,
                              params);
    }
    const std::string pair_size{args.option("pair-size", "no")};
    if (pair_size != "yes" && pair_size != "no") {
      throw std::invalid_argument("--pair-size must be 'yes' or 'no'");
    }
    args.done();
    std::ifstream input{argv[1]};
    if (!input) {
      throw std::runtime_error(std::string{"could not open file "} + argv[1]);
    }
    NftInterpreter<T> interpreter{std::move(instance), args.files, dump,
                                  pair_size == "yes"};
    interpreter.run_program(input);
  } catch (const std::bad_alloc &) {
    throw;
  } catch (const std::exception &error) {
    std::cerr << "error: " << error.what() << std::endl;
    return 2;
  }
  return 0;
}

#endif
