// The NFT interpreter (interpreter/nft_interpreter.h) on mata's NFTs, read from
// the '.mata' files as they are. A language is an NFT of one level.
//
//   --jump=repeat-symbol|no-jump  the mata::nft::JumpMode of every operation:
//       mata's default, or z3-noodler's, with which compose() and apply() take
//       the fast algorithms of NFTs without jumps.
//   --normalize=no|yes  'yes' removes epsilon from the result of project_to,
//       apply, compose and concat, matching the form OpenFst gives when its
//       --normalize=yes is passed (drops epsilon from projections).
//   --intervals=no|yes  'yes' converts the loaded NFTs to interval NFTs
//       (mata::nftintv::NftIntv::from_nft(), outside the timed operations) and
//       runs every operation on them; only with the default --jump and
//       --normalize, as NftIntv has JumpMode::RepeatSymbol jumps only.
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <mata/nfaintv/nfaintv.hh>
#include <mata/nft/nft.hh>
#include <mata/nftintv/nftintv.hh>
#include <mata/nftintv/operations.hh>

#include "interpreter/nft_interpreter.h"
#include "utils/args.hh"
#include "utils/nft_load.hh"

using mata::nft::Nft;
using mata::nftintv::NftIntv;

namespace {

NftInstance<NftIntv> interval_instance(bench::Args &args) {
  if (args.option("jump", "repeat-symbol") != "repeat-symbol" ||
      args.option("normalize", "no") != "no") {
    throw std::invalid_argument(
        "--intervals=yes takes only --jump=repeat-symbol and --normalize=no");
  }
  namespace intv = mata::nftintv;
  // The language of an identity NFT, the form of a language operand: its
  // one-level projection read as an interval NFA, as mata's interval string
  // solving does.
  const auto language_of = [](const NftIntv &identity) {
    NftIntv language{intv::project_to(identity, 0)};
    return mata::nfaintv::NfaIntv{std::move(language.delta),
                                  std::move(language.initial),
                                  std::move(language.final)};
  };

  NftInstance<NftIntv> instance{};
  instance.load = [](const std::vector<std::string> &files) {
    const std::vector<Nft> nfts{bench::load_nft_sections(files)};
    return bench::measure("intervalconversion", [&] {
      std::vector<NftIntv> result{};
      result.reserve(nfts.size());
      for (const Nft &nft : nfts) {
        result.push_back(NftIntv::from_nft(nft));
      }
      return result;
    });
  };
  instance.compose = [](const NftIntv &lhs, const NftIntv &rhs) {
    return intv::compose(lhs, rhs, 1, 0, true);
  };
  instance.image = [language_of](const NftIntv &language,
                                 const NftIntv &transducer) {
    return transducer.apply(language_of(language), 0, true);
  };
  instance.preimage = [language_of](const NftIntv &transducer,
                                    const NftIntv &language) {
    return transducer.apply(language_of(language), 1, true);
  };
  instance.domain = [](const NftIntv &nft) { return intv::project_to(nft, 0); };
  instance.range = [](const NftIntv &nft) { return intv::project_to(nft, 1); };
  instance.invert = [](const NftIntv &nft) { return intv::invert_levels(nft); };
  instance.trim = [](const NftIntv &nft) {
    NftIntv result{nft};
    result.trim();
    return result;
  };
  instance.uni = [](const NftIntv &lhs, const NftIntv &rhs) {
    return intv::union_nondet(lhs, rhs);
  };
  instance.concat = [](const NftIntv &lhs, const NftIntv &rhs) {
    return intv::concatenate(lhs, rhs);
  };
  instance.is_empty = [](const NftIntv &nft) { return nft.is_lang_empty(); };
  // In interval transitions, each of which may stand for many symbols.
  instance.size = [](const NftIntv &nft) {
    return std::pair{nft.num_of_states(), nft.delta.num_of_transitions()};
  };
  // Widened symbol by symbol: for --dump only.
  instance.write = [](const NftIntv &nft, std::ostream &out) {
    bench::write_mata_section(out, bench::to_pair_transducer(nft.to_nft()));
  };
  return instance;
}

} // namespace

int main(int argc, char **argv) {
  // The representation decides the instance's type, so it is read before
  // nft_interpreter_main() reads the other options; each instance asks for it
  // again, so that Args::done() knows it.
  bench::Args peek{argc - 1, argv + 1};
  const std::string intervals{peek.option("intervals", "no")};
  if (intervals == "yes") {
    return nft_interpreter_main<NftIntv>(argc, argv, [](bench::Args &args) {
      args.option("intervals", "no");
      return interval_instance(args);
    });
  }
  if (intervals != "no") {
    std::cerr << "error: --intervals=" << intervals << std::endl;
    return 2;
  }
  return nft_interpreter_main<Nft>(argc, argv, [](bench::Args &args) {
    args.option("intervals", "no");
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
