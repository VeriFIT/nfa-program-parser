// Loading of the transducers a benchmark program is given: '.mata' files of
// '@NFT-explicit' sections, read by the pinned libmata, and their form as
// transducers whose transitions read a pair of symbols, the form the other
// libraries take.
#ifndef NFT_LOAD_HH
#define NFT_LOAD_HH

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include <mata/alphabet.hh>
#include <mata/nft/builder.hh>
#include <mata/nft/nft.hh>
#include <mata/parser/parser.hh>

#include "bench.hh"

namespace bench {

/// Every section of every file of @p files, in order, as an NFT. Symbols are
/// read as the numbers they are written as, '<eps>' as EPSILON. Times
/// 'mataparsing'.
inline std::vector<mata::nft::Nft>
load_nft_sections(const std::vector<std::string> &files) {
  return measure("mataparsing", [&] {
    mata::IntAlphabet alphabet{};
    std::vector<mata::nft::Nft> nfts{};
    for (const std::string &file : files) {
      std::ifstream fs{file};
      if (!fs) {
        throw std::runtime_error("could not open file: " + file);
      }
      for (const mata::parser::ParsedSection &section :
           mata::parser::parse_mf(fs, true)) {
        if (!section.type.starts_with("NFT")) {
          throw std::runtime_error(file + ": a section is not an NFT");
        }
        nfts.push_back(mata::nft::builder::construct(section, &alphabet));
      }
    }
    return nfts;
  });
}

/// A transducer of two tapes, input and output, whose transitions read a
/// symbol or epsilon on each tape.
struct PairTransducer {
  struct Transition {
    size_t source;
    mata::Symbol input;
    mata::Symbol output;
    size_t target;
  };

  size_t num_of_states{};
  std::vector<size_t> initial{};
  std::vector<size_t> final{};
  std::vector<Transition> transitions{};
};

/// @p nft, an NFT of two levels, as a PairTransducer: its states of level 0,
/// and a transition for every two consecutive transitions through a state of
/// level 1. A jump, a transition from level 0 to level 0, reads its symbol on
/// both tapes, as JumpMode::RepeatSymbol reads it. Epsilon stays EPSILON. An
/// NFT of one level, a language, gives its identity transducer.
inline PairTransducer to_pair_transducer(const mata::nft::Nft &nft) {
  using mata::nft::Level;
  if (nft.levels.num_of_levels != 2 && nft.levels.num_of_levels != 1) {
    throw std::runtime_error("an NFT of " +
                             std::to_string(nft.levels.num_of_levels) +
                             " levels is not a transducer of two tapes");
  }
  const size_t num_of_states{nft.num_of_states()};
  const auto level = [&](mata::nft::State state) -> Level {
    return nft.levels.num_of_levels == 1 ? 0 : nft.levels[state];
  };
  const auto check_symbol = [](mata::Symbol symbol) {
    if (symbol == mata::nft::DONT_CARE) {
      throw std::runtime_error("DONT_CARE has no pair form");
    }
  };

  PairTransducer result{};
  std::vector<size_t> renaming(num_of_states, SIZE_MAX);
  const auto rename = [&](mata::nft::State state) {
    if (renaming[state] == SIZE_MAX) {
      renaming[state] = result.num_of_states++;
    }
    return renaming[state];
  };
  for (mata::nft::State source{0}; source < num_of_states; ++source) {
    if (level(source) != 0) {
      continue;
    }
    for (const mata::nfa::SymbolPost &first : nft.delta[source]) {
      check_symbol(first.symbol);
      for (const mata::nft::State middle : first.targets) {
        if (level(middle) == 0) {
          result.transitions.push_back({rename(source), first.symbol,
                                        first.symbol, rename(middle)});
          continue;
        }
        for (const mata::nfa::SymbolPost &second : nft.delta[middle]) {
          check_symbol(second.symbol);
          for (const mata::nft::State target : second.targets) {
            if (level(target) != 0) {
              throw std::runtime_error("a transition from level 1 to level 1");
            }
            result.transitions.push_back({rename(source), first.symbol,
                                          second.symbol, rename(target)});
          }
        }
      }
    }
  }
  for (const mata::nft::State state : nft.initial) {
    if (level(state) != 0) {
      throw std::runtime_error("an initial state of level 1");
    }
    result.initial.push_back(rename(state));
  }
  for (const mata::nft::State state : nft.final) {
    if (level(state) != 0) {
      throw std::runtime_error("a final state of level 1");
    }
    result.final.push_back(rename(state));
  }
  return result;
}

/// Writes @p pair as an '@NFT-explicit' section of two levels, which
/// load_nft_sections() reads back: a state of level 1 for every transition,
/// '<eps>' for EPSILON.
inline void write_mata_section(std::ostream &out, const PairTransducer &pair) {
  const auto symbol = [](mata::Symbol value) {
    return value == mata::nft::EPSILON ? std::string{"<eps>"}
                                       : std::to_string(value);
  };
  out << "@NFT-explicit\n%Alphabet-auto\n%Initial";
  for (const size_t state : pair.initial) {
    out << " q" << state;
  }
  out << "\n%Final";
  for (const size_t state : pair.final) {
    out << " q" << state;
  }
  const size_t num_of_states{pair.num_of_states + pair.transitions.size()};
  out << "\n%Levels";
  for (size_t state{0}; state < num_of_states; ++state) {
    out << " q" << state << ':' << (state < pair.num_of_states ? 0 : 1);
  }
  out << "\n%LevelsNum 2\n";
  size_t middle{pair.num_of_states};
  for (const PairTransducer::Transition &transition : pair.transitions) {
    out << 'q' << transition.source << ' ' << symbol(transition.input) << " q"
        << middle << "\nq" << middle << ' ' << symbol(transition.output)
        << " q" << transition.target << '\n';
    ++middle;
  }
}

/// The symbols of a set of transducers as dense labels 1, 2, ... in the order
/// of the symbols, the label 0 being epsilon, for libraries whose labels are
/// small integers.
class Labels {
public:
  explicit Labels(const std::vector<PairTransducer> &transducers) {
    for (const PairTransducer &transducer : transducers) {
      for (const PairTransducer::Transition &transition :
           transducer.transitions) {
        symbols_.push_back(transition.input);
        symbols_.push_back(transition.output);
      }
    }
    std::ranges::sort(symbols_);
    const auto [last, end] = std::ranges::unique(symbols_);
    symbols_.erase(last, end);
    std::erase(symbols_, mata::nft::EPSILON);
    for (size_t index{0}; index < symbols_.size(); ++index) {
      labels_.emplace(symbols_[index], index + 1);
    }
  }

  /// The label of @p symbol; 0 for EPSILON.
  size_t label(mata::Symbol symbol) const {
    return symbol == mata::nft::EPSILON ? 0 : labels_.at(symbol);
  }

  /// The symbol of the label @p label, which is not 0.
  mata::Symbol symbol(size_t label) const { return symbols_.at(label - 1); }

  /// The number of symbols, epsilon not counted.
  size_t size() const { return symbols_.size(); }

private:
  std::vector<mata::Symbol> symbols_{};
  std::unordered_map<mata::Symbol, size_t> labels_{};
};

/// The loader of an interpreter whose library takes PairTransducers: every
/// section of every file, converted by the pinned libmata (timed as
/// 'mataparsing' and 'pairconversion') and then by @p convert, given the
/// labels of all the transducers, into the library's transducer; @p convert
/// times the construction itself as 'construction'. The labels are kept in
/// @p labels, if given, to map the labels of results back to symbols.
template <typename Convert>
auto load_through_pairs(Convert convert,
                        std::shared_ptr<std::optional<Labels>> labels = {}) {
  using Transducer = std::invoke_result_t<Convert &, const PairTransducer &,
                                          const Labels &>;
  return [convert, labels](const std::vector<std::string> &files) {
    const std::vector<mata::nft::Nft> nfts{load_nft_sections(files)};
    const std::vector<PairTransducer> pairs{measure("pairconversion", [&] {
      std::vector<PairTransducer> result{};
      result.reserve(nfts.size());
      for (const mata::nft::Nft &nft : nfts) {
        result.push_back(to_pair_transducer(nft));
      }
      return result;
    })};
    const Labels &used{labels ? labels->emplace(pairs) : Labels{pairs}};
    std::vector<Transducer> result{};
    result.reserve(pairs.size());
    for (const PairTransducer &pair : pairs) {
      result.push_back(convert(pair, used));
    }
    return result;
  };
}

} // namespace bench

#endif
