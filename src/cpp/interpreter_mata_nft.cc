// The NFT interpreter (interpreter/nft_interpreter.h) on mata's NFTs, read from
// the '.mata' files as they are. A language is an NFT of one level.
//
//   --jump=repeat-symbol|no-jump  the mata::nft::JumpMode of every operation:
//       mata's default, or z3-noodler's, with which compose() and apply() take
//       the fast algorithms of NFTs without jumps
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
    // The language of an identity NFT, the form of a language operand.
    const auto language_of = [jump](const Nft &identity) {
      return mata::nft::project_to(identity, 0, jump).to_nfa_move();
    };

    NftInstance<Nft> instance{};
    instance.load = [](const std::vector<std::string> &files) {
      return bench::load_nft_sections(files);
    };
    instance.compose = [jump](const Nft &lhs, const Nft &rhs) {
      return mata::nft::compose(lhs, rhs, 1, 0, true, jump);
    };
    instance.image = [jump, language_of](const Nft &language,
                                         const Nft &transducer) {
      return transducer.apply(language_of(language), 0, true, jump);
    };
    instance.preimage = [jump, language_of](const Nft &transducer,
                                            const Nft &language) {
      return transducer.apply(language_of(language), 1, true, jump);
    };
    instance.domain = [jump](const Nft &nft) {
      return mata::nft::project_to(nft, 0, jump);
    };
    instance.range = [jump](const Nft &nft) {
      return mata::nft::project_to(nft, 1, jump);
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
    instance.concat = [](const Nft &lhs, const Nft &rhs) {
      return mata::nft::concatenate(lhs, rhs);
    };
    instance.is_empty = [](const Nft &nft) { return nft.is_lang_empty(); };
    instance.size = [](const Nft &nft) {
      return std::pair{nft.num_of_states(), nft.delta.num_of_transitions()};
    };
    return instance;
  });
}
