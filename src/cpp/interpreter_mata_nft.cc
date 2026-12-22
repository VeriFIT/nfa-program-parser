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
//   --compose=fold|chain|lazy  how compose and composeall compose:
//       fold   mata::nft::compose() folded from the left (the default);
//       chain  mata::nft::compose_chain() on all operands at once;
//       lazy   compose and composeall only record the chain of operands, and
//              is_empty decides mata::nft::is_compose_chain_lang_empty() on
//              it, which stops at the first accepting tuple ('answer' times
//              both). Only the composition programs run in this mode; the
//              size of a pending chain is 0 states, 0 transitions.
//   --minimize=no|auto|always  the mata::nft::ChainMinimization of
//       --compose=chain: 'auto' lets compose_chain() decide per operand and
//       intermediate result whether minimizing pays off.
//   Both other than their default take only the default --jump and
//   --normalize.
#include <cstddef>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <mata/nfaintv/nfaintv.hh>
#include <mata/nft/chain.hh>
#include <mata/nft/nft.hh>
#include <mata/nftintv/nftintv.hh>
#include <mata/nftintv/operations.hh>

#include "interpreter/nft_interpreter.h"
#include "utils/args.hh"
#include "utils/nft_load.hh"

using mata::nft::ChainMinimization;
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

// A composition --compose=lazy has not done: the operands [begin, end) of one
// shared vector, in order. A loaded NFT is a chain of itself; composing chains
// that are adjacent in the same vector, as composeall's are, copies nothing.
struct Chain {
  std::shared_ptr<const std::vector<Nft>> nfts{};
  size_t begin{0};
  size_t end{0};

  std::span<const Nft> operands() const {
    return std::span{*nfts}.subspan(begin, end - begin);
  }
};

Chain chain_of(std::span<const Chain> chains) {
  bool adjacent{true};
  for (size_t i{1}; i < chains.size(); ++i) {
    adjacent = adjacent && chains[i].nfts == chains[0].nfts &&
               chains[i].begin == chains[i - 1].end;
  }
  if (adjacent) {
    return Chain{chains.front().nfts, chains.front().begin, chains.back().end};
  }
  auto nfts{std::make_shared<std::vector<Nft>>()};
  for (const Chain &chain : chains) {
    const std::span<const Nft> operands{chain.operands()};
    nfts->insert(nfts->end(), operands.begin(), operands.end());
  }
  return Chain{nfts, 0, nfts->size()};
}

NftInstance<Chain> lazy_instance(bench::Args &args) {
  args.option("compose", "fold"); // main() has read it.
  if (args.option("jump", "repeat-symbol") != "repeat-symbol" ||
      args.option("normalize", "no") != "no" ||
      args.option("minimize", "no") != "no") {
    throw std::invalid_argument(
        "--compose=lazy takes only --jump=repeat-symbol, --normalize=no, "
        "--minimize=no");
  }
  NftInstance<Chain> instance{};
  instance.load = [](const std::vector<std::string> &files) {
    const auto nfts{std::make_shared<const std::vector<Nft>>(
        bench::load_nft_sections(files))};
    std::vector<Chain> result{};
    for (size_t i{0}; i < nfts->size(); ++i) {
      result.push_back(Chain{nfts, i, i + 1});
    }
    return result;
  };
  instance.compose = [](const Chain &lhs, const Chain &rhs) {
    return chain_of(std::vector<Chain>{lhs, rhs});
  };
  instance.compose_all = chain_of;
  instance.is_empty = [](const Chain &chain) {
    const std::span<const Nft> operands{chain.operands()};
    return operands.size() == 1
               ? operands.front().is_lang_empty()
               : mata::nft::is_compose_chain_lang_empty(operands);
  };
  instance.size = [](const Chain &chain) {
    const std::span<const Nft> operands{chain.operands()};
    return operands.size() == 1
               ? std::pair{operands.front().num_of_states(),
                           operands.front().delta.num_of_transitions()}
               : std::pair<size_t, size_t>{0, 0};
  };
  // Composed eagerly: for --dump only.
  instance.write = [](const Chain &chain, std::ostream &out) {
    bench::write_mata_section(
        out,
        bench::to_pair_transducer(mata::nft::compose_chain(chain.operands())));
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
  // A lazy composition is another type as well.
  if (peek.option("compose", "fold") == "lazy") {
    return nft_interpreter_main<Chain>(argc, argv, lazy_instance);
  }
  return nft_interpreter_main<Nft>(argc, argv, [](bench::Args &args) {
    args.option("intervals", "no");
    const std::string compose_mode{args.option("compose", "fold")};
    if (compose_mode != "fold" && compose_mode != "chain") {
      throw std::invalid_argument("--compose=" + compose_mode);
    }
    const std::string minimize{args.option("minimize", "no")};
    if (minimize != "no" && minimize != "auto" && minimize != "always") {
      throw std::invalid_argument("--minimize=" + minimize);
    }
    if (minimize != "no" && compose_mode != "chain") {
      throw std::invalid_argument("--minimize=" + minimize +
                                  " takes --compose=chain");
    }
    const ChainMinimization minimization{
        minimize == "auto"     ? ChainMinimization::Auto
        : minimize == "always" ? ChainMinimization::Always
                               : ChainMinimization::None};
    if (compose_mode == "chain" &&
        (args.option("jump", "repeat-symbol") != "repeat-symbol" ||
         args.option("normalize", "no") != "no")) {
      throw std::invalid_argument(
          "--compose=chain takes only --jump=repeat-symbol and --normalize=no");
    }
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
    if (compose_mode == "chain") {
      instance.compose_all = [minimization](std::span<const Nft> operands) {
        return mata::nft::compose_chain(operands, minimization);
      };
      instance.compose = [minimization](const Nft &lhs, const Nft &rhs) {
        return mata::nft::compose_chain(std::vector<Nft>{lhs, rhs},
                                        minimization);
      };
    }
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
    // The pairs read as letters, epsilon included; trimmed, as OpenFst's
    // Intersect connects and foma's fsm_intersect prunes.
    instance.intersection = [jump](const Nft &lhs, const Nft &rhs) {
      Nft result{mata::nft::intersection(lhs, rhs, nullptr, jump)};
      result.trim();
      return result;
    };
    instance.revert = [](const Nft &nft) { return mata::nft::revert(nft); };
    instance.determinize = [](const Nft &nft) {
      return mata::nft::determinize(nft);
    };
    instance.minimize = [](const Nft &nft) {
      // The default jump mode: older mata versions have no jump parameter.
      return mata::nft::minimize(nft);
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
