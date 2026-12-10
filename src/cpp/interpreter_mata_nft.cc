// The NFT interpreter (interpreter/nft_interpreter.h) on mata's NFTs, read from
// the '.mata' files as they are. A language is an NFT of one level.
//
//   --jump=repeat-symbol|no-jump  the mata::nft::JumpMode of every operation:
//       mata's default, or z3-noodler's, with which compose() and apply() take
//       the fast algorithms of NFTs without jumps.
//   --normalize=no|yes  'yes' removes epsilon from the result of project_to,
//       apply, compose and concat, matching the form OpenFst gives when its
//       --normalize=yes is passed (drops epsilon from projections).
#include <string>
#include <utility>
#include <vector>

#include <mata/nft/nft.hh>

#include "interpreter/nft_interpreter.h"
#include "utils/args.hh"
#include "utils/nft_load.hh"

using mata::nft::Nft;

int main(int argc, char **argv) {
  return nft_interpreter_main<Nft>(argc, argv, [](bench::Args &args) {
    const std::string jump_name{args.option("jump", "repeat-symbol")};
    if (jump_name != "repeat-symbol" && jump_name != "no-jump") {
      throw std::invalid_argument("--jump=" + jump_name);
    }
    const mata::nft::JumpMode jump{jump_name == "no-jump"
                                       ? mata::nft::JumpMode::NoJump
                                       : mata::nft::JumpMode::RepeatSymbol};
    const std::string normalize{args.option("normalize", "no")};
    const bool normal{normalize == "yes"};
    if (!normal && normalize != "no") {
      throw std::invalid_argument("--normalize=" + normalize);
    }
    // Removes epsilon and trims, so mata gives the form OpenFst gives when its
    // --normalize=yes is passed. Used after project_to/apply/compose/concat.
    const auto normal_or = [normal](Nft result) {
      if (normal) {
        result.remove_epsilon();
        result.trim();
      }
      return result;
    };
    // The language of an identity NFT, the form of a language operand.
    const auto language_of = [jump](const Nft &identity) {
      return mata::nft::project_to(identity, 0, jump).to_nfa_move();
    };

    NftInstance<Nft> instance{};
    instance.load = [](const std::vector<std::string> &files) {
      return bench::load_nft_sections(files);
    };
    instance.compose = [jump, normal_or](const Nft &lhs, const Nft &rhs) {
      return normal_or(mata::nft::compose(lhs, rhs, 1, 0, true, jump));
    };
    instance.image = [jump, normal_or, language_of](const Nft &language,
                                                    const Nft &transducer) {
      return normal_or(transducer.apply(language_of(language), 0, true, jump));
    };
    instance.preimage = [jump, normal_or, language_of](const Nft &transducer,
                                                     const Nft &language) {
      return normal_or(transducer.apply(language_of(language), 1, true, jump));
    };
    instance.domain = [jump, normal_or](const Nft &nft) {
      return normal_or(mata::nft::project_to(nft, 0, jump));
    };
    instance.range = [jump, normal_or](const Nft &nft) {
      return normal_or(mata::nft::project_to(nft, 1, jump));
    };
    instance.invert = [jump](const Nft &nft) {
      return mata::nft::invert_levels(nft, jump);
    };
    instance.trim = [](const Nft &nft) {
      Nft result{nft};
      result.trim();
      return result;
    };
    instance.uni = [](const Nft &lhs, const Nft &rhs) {
      return mata::nft::union_nondet(lhs, rhs);
    };
    instance.concat = [normal_or](const Nft &lhs, const Nft &rhs) {
      return normal_or(mata::nft::concatenate(lhs, rhs));
    };
    instance.is_empty = [](const Nft &nft) { return nft.is_lang_empty(); };
    instance.size = [](const Nft &nft) {
      return std::pair{nft.num_of_states(), nft.delta.num_of_transitions()};
    };
    instance.pair_size = [](const Nft &nft) {
      if (nft.levels.num_of_levels == 1) {
        return std::pair{nft.num_of_states(), nft.delta.num_of_transitions()};
      }
      if (nft.levels.num_of_levels != 2) {
        throw std::runtime_error("--pair-size requires one or two levels");
      }
      size_t states{0};
      size_t edges{0};
      for (mata::nft::State source{0}; source < nft.num_of_states(); ++source) {
        if (nft.levels[source] != 0) {
          continue;
        }
        ++states;
        for (const auto &first : nft.delta[source]) {
          for (const auto target : first.targets) {
            if (nft.levels[target] == 0) {
              ++edges;
            } else {
              for (const auto &second : nft.delta[target]) {
                edges += second.targets.size();
              }
            }
          }
        }
      }
      return std::pair{states, edges};
    };
    instance.write = [](const Nft &nft, std::ostream &out) {
      bench::write_mata_section(out, bench::to_pair_transducer(nft));
    };
    return instance;
  });
}
