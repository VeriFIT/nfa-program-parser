// The harness' C++ interpreter on mata's interval NFAs (mata::nfaintv).
// Loads the '.mata' inputs with the shared reader (bitvector inputs get
// mintermized) and converts each NFA with NfaIntv::from_nfa(), so that the
// same '@NFA-bits'/'@NFA-explicit' inputs feed every mata variant.

#include <fstream>
#include <iostream>
#include <vector>

#include <mata/applications/strings.hh>
#include <mata/nfa/nfa.hh>
#include <mata/nft/nft.hh>
#include <mata/nfaintv/nfaintv.hh>

#include "interpreter/interpreter.h"
#include "interpreter/parser.h"
#include "utils/bench.hh"
#include "utils/common.h"
#include "utils/mata_load.hh"

using mata::nfaintv::NfaIntv;

int main(int argc, char **argv) {
  if (argc < 2) {
    std::cerr
        << "error: Program expects at least one argument, try '--help' for help"
        << std::endl;
    return -1;
  }

  if (std::string(argv[1]) == "-h" || std::string(argv[1]) == "--help") {
    std::cout << "arguments: input.emp|input.matasc [--param=NAME=VALUE]* "
                 "[arguments]* [aut.mata]*"
              << std::endl;
    return 0;
  }

  std::cout << std::boolalpha;
  Params params = parse_input_args(argc, argv);

  // The symbols of all loaded inputs: mata's interpreter complements over the
  // alphabet its NFAs share. nfaintv::complement() with an empty alphabet uses
  // only the operand's own intervals, so '(compl aut)' would miss every word
  // over a symbol only the other inputs use.
  std::vector<mata::nfaintv::Interval> alphabet{};
  Instance<NfaIntv> intvInst;
  intvInst.load = [&alphabet](const std::vector<std::string> &files) {
    const std::vector<mata::nfa::Nfa> nfas{bench::load_nfas(files)};
    std::vector<NfaIntv> result{};
    result.reserve(nfas.size());
    for (const mata::nfa::Nfa &nfa : nfas) {
      result.push_back(NfaIntv::from_nfa(nfa));
    }
    if (!nfas.empty()) {
      for (const mata::Symbol symbol :
           nfas[0].alphabet->get_alphabet_symbols()) {
        alphabet.emplace_back(symbol);
      }
    }
    return result;
  };
  intvInst.intersection = [](const NfaIntv &a1,
                             const NfaIntv &a2) -> NfaIntv {
    NfaIntv aut{bench::measure("intersection",
                               [&] { return mata::nfaintv::intersection(a1, a2); })};
    bench::measure("trim", [&] { aut.trim(); });
    return aut;
  };
  intvInst.inter_all =
      [](const std::vector<NfaIntv> &auts) -> NfaIntv {
    assert(auts.size() > 0);
    NfaIntv tmp = auts[0];
    for (size_t i = 1; i < auts.size(); i++) {
      tmp = bench::measure("intersection", [&] {
        return mata::nfaintv::intersection(tmp, auts[i]);
      });
      bench::measure("trim", [&] { tmp.trim(); });
    }
    return tmp;
  };
  intvInst.uni = [](const NfaIntv &a1, const NfaIntv &a2) -> NfaIntv {
    NfaIntv aut = a1;
    bench::measure("uni", [&] { aut.unite_nondet_with(a2); });
    bench::measure("trim", [&] { aut.trim(); });
    return aut;
  };
  intvInst.uni_all =
      [](const std::vector<NfaIntv> &auts) -> NfaIntv {
    assert(auts.size() > 0);
    NfaIntv tmp = auts[0];
    for (size_t i = 1; i < auts.size(); i++) {
      bench::measure("uni", [&] { tmp.unite_nondet_with(auts[i]); });
      bench::measure("trim", [&] { tmp.trim(); });
    }
    return tmp;
  };
  intvInst.concat = [](const NfaIntv &a1, const NfaIntv &a2) -> NfaIntv {
    NfaIntv aut = a1;
    bench::measure("concat", [&] { aut.concatenate(a2); });
    bench::measure("trim", [&] { aut.trim(); });
    return aut;
  };
  intvInst.complement = [&alphabet](const NfaIntv &a1) -> NfaIntv {
    NfaIntv aut{bench::measure("compl", [&] {
      return mata::nfaintv::complement(
          a1, alphabet, {{"algorithm", "classical"}, {"minimize", "false"}});
    })};
    bench::measure("trim", [&] { aut.trim(); });
    return aut;
  };
  intvInst.is_empty = [](const NfaIntv &a1) -> bool {
    const bool empty{
        bench::measure("emptiness_check", [&] { return a1.is_lang_empty(); })};
    bench::report("result", empty);
    return empty;
  };
  intvInst.determinize = [](const NfaIntv &a1) -> NfaIntv {
    return bench::measure("determinize", [&] {
      return mata::nfaintv::determinize(a1, {});
    });
  };
  intvInst.minimize = [](const NfaIntv &a1) -> NfaIntv {
    return bench::measure("minimize",
                          [&] { return mata::nfaintv::minimize(a1); });
  };
  intvInst.is_included = [](const NfaIntv &a1, const NfaIntv &a2) -> bool {
    const bool incl{bench::measure("inclusion_check", [&] {
      return mata::nfaintv::is_included(a1, a2);
    })};
    bench::report("result", incl);
    return incl;
  };
  intvInst.words_of_lengths = [](const NfaIntv &a1,
                                 const std::vector<unsigned> &lengths) -> bool {
    const mata::nft::Nft nft{a1.to_nfa(), lengths.size()};
    const std::optional<std::vector<mata::Word>> words{
        bench::measure("words_of_lengths", [&] {
          return mata::applications::strings::get_words_of_lengths(nft,
                                                                   lengths);
        })};
    bench::report("result", words.has_value() ? "sat" : "unsat");
    return words.has_value();
  };

  if (matasc::is_script(params.program)) {
    return run_script(params.program, intvInst, params.automata);
  }

  std::ifstream input(params.program);

  if (!input.is_open()) {
    std::cerr << "error: could not open file " << params.program << std::endl;
    return -1;
  }

  try {
    Interpreter<NfaIntv> interpret(intvInst, params.automata);
    bench::measure("overall", [&] { interpret.run_program(input); });
  } catch (const std::exception &exc) {
    std::cerr << "error: " << exc.what();
    return -1;
  }
}
