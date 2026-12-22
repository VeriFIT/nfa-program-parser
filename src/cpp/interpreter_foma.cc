// The NFT interpreter (interpreter/nft_interpreter.h) on foma's transducers
// (struct fsm of libfoma), read from the '.mata' files by libmata. A symbol is
// the decimal string of its mata symbol, epsilon is foma's EPSILON; a language
// is foma's form of it, an fsm whose arcs read the same symbol on both sides.
//
//   --minimal=no|yes  'yes' is foma as it comes: g_minimal = 1, with which
//       fsm_minimize() minimizes, and emptiness by fsm_isempty(). The default
//       'no' sets g_minimal = 0, with which fsm_minimize() only determinizes
//       and prunes, and checks emptiness by pruning, as mata searches.
//       fsm_minimize() runs whatever g_minimal is (foma has no switch for it):
//       in compose() on both operands, in concat() on its result and in
//       fsm_isempty() on a copy of its operand.
//
// Every operation of foma consumes its operands: the lambdas copy them with
// fsm_copy(), which the timings include.
#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

#include "interpreter/nft_interpreter.h"
#include "utils/args.hh"
#include "utils/nft_load.hh"

// Last: its macros EPSILON, UNKNOWN and IDENTITY would replace mata's names.
#include <fomalib.h>
#undef EPSILON
#undef UNKNOWN
#undef IDENTITY

// Defined in foma's mem.c and constructions.c, not declared by fomalib.h.
extern "C" int g_minimal;
extern "C" void fsm_count(fsm *net);

namespace {

using Fsm = std::shared_ptr<fsm>;

Fsm own(fsm *net) {
  return Fsm{net, [](fsm *owned) { fsm_destroy(owned); }};
}

fsm *copy(const Fsm &net) { return fsm_copy(net.get()); }

// foma's operations take state 0 as the only initial state: the initial state
// becomes 0, or a new state 0 goes to several by epsilon.
Fsm construct(const bench::PairTransducer &pair, const bench::Labels &labels) {
  const size_t num_initial{pair.initial.size()};
  const bool fresh_initial{num_initial > 1};
  const auto state = [&](size_t original) -> int {
    if (fresh_initial) {
      return static_cast<int>(original + 1);
    }
    if (num_initial == 1 && (original == pair.initial[0] || original == 0)) {
      return static_cast<int>(original == 0 ? pair.initial[0] : 0);
    }
    return static_cast<int>(original);
  };

  fsm_construct_handle *handle{fsm_construct_init(const_cast<char *>(""))};
  // foma's number of each label used, EPSILON for 0.
  std::vector<int> symbols(labels.size() + 1, -1);
  const auto symbol = [&](mata::Symbol mata_symbol) {
    const size_t label{labels.label(mata_symbol)};
    int &number{symbols[label]};
    if (number == -1) {
      std::string name{label == 0 ? "@_EPSILON_SYMBOL_@"
                                  : std::to_string(mata_symbol)};
      number = fsm_construct_add_symbol(handle, name.data());
    }
    return number;
  };
  for (const bench::PairTransducer::Transition &transition : pair.transitions) {
    fsm_construct_add_arc_nums(
        handle, state(transition.source), state(transition.target),
        symbol(transition.input), symbol(transition.output));
  }
  if (fresh_initial) {
    const int epsilon{symbol(mata::nft::EPSILON)};
    for (const size_t initial : pair.initial) {
      fsm_construct_add_arc_nums(handle, 0, state(initial), epsilon, epsilon);
    }
  }
  for (const size_t final : pair.final) {
    fsm_construct_set_final(handle, state(final));
    if (fresh_initial && std::ranges::count(pair.initial, final) > 0) {
      fsm_construct_set_final(handle, 0);
    }
  }
  if (num_initial > 0) {
    fsm_construct_set_initial(handle, 0);
  }
  return own(fsm_construct_done(handle));
}

} // namespace

int main(int argc, char **argv) {
  return nft_interpreter_main<Fsm>(argc, argv, [](bench::Args &args) {
    const std::string minimal{args.option("minimal", "no")};
    if (minimal != "no" && minimal != "yes") {
      throw std::invalid_argument("--minimal=" + minimal);
    }
    g_minimal = minimal == "yes" ? 1 : 0;

    NftInstance<Fsm> instance{};
    instance.load = bench::load_through_pairs(
        [](const bench::PairTransducer &pair, const bench::Labels &labels) {
          return bench::measure("construction",
                                [&] { return construct(pair, labels); });
        });
    // foma's upper side is the input tape: compose() matches the lower side of
    // lhs with the upper side of rhs. Its default bistate composition
    // (g_compose_tristate = 0) is kept; it prunes its result.
    instance.compose = [](const Fsm &lhs, const Fsm &rhs) {
      return own(fsm_compose(copy(lhs), copy(rhs)));
    };
    instance.image = [](const Fsm &language, const Fsm &transducer) {
      return own(fsm_lower(fsm_compose(copy(language), copy(transducer))));
    };
    instance.preimage = [](const Fsm &transducer, const Fsm &language) {
      return own(fsm_upper(fsm_compose(copy(transducer), copy(language))));
    };
    instance.domain = [](const Fsm &net) { return own(fsm_upper(copy(net))); };
    instance.range = [](const Fsm &net) { return own(fsm_lower(copy(net))); };
    instance.invert = [](const Fsm &net) { return own(fsm_invert(copy(net))); };
    // foma's 'prune net': only the coaccessible states. foma has no pass for
    // the accessible ones; its constructions keep only those.
    instance.trim = [](const Fsm &net) {
      return own(fsm_coaccessible(copy(net)));
    };
    instance.uni = [](const Fsm &lhs, const Fsm &rhs) {
      return own(fsm_union(copy(lhs), copy(rhs)));
    };
    instance.concat = [](const Fsm &lhs, const Fsm &rhs) {
      return own(fsm_concat(copy(lhs), copy(rhs)));
    };
    // fsm_intersect() matches the arcs' pairs of symbols, but first minimizes
    // both operands (whatever --minimal is), whose determinization takes
    // epsilon closures: an arc of two epsilons is skipped there, where mata's
    // intersection reads it as an ordinary letter.
    instance.intersection = [](const Fsm &lhs, const Fsm &rhs) {
      return own(fsm_intersect(copy(lhs), copy(rhs)));
    };
    // fsm_reverse() keeps every arc's input on the input tape; mata's revert()
    // swaps the tapes of every pair, hence fsm_invert() too.
    instance.revert = [](const Fsm &net) {
      return own(fsm_invert(fsm_reverse(copy(net))));
    };
    instance.determinize = [](const Fsm &net) {
      return own(fsm_determinize(copy(net)));
    };
    // Truly minimized whatever --minimal says (which only switches foma's own
    // calls of fsm_minimize()), as mata's minimize() and OpenFst's Determinize
    // + Minimize.
    instance.minimize = [](const Fsm &net) {
      fsm *result{copy(net)};
      const int saved{g_minimal};
      g_minimal = 1;
      result = fsm_minimize(result);
      g_minimal = saved;
      return own(result);
    };
    if (minimal == "yes") {
      instance.is_empty = [](const Fsm &net) {
        return fsm_isempty(net.get()) == 1;
      };
    } else {
      instance.is_empty = [](const Fsm &net) {
        fsm *pruned{copy(net)};
        // fsm_coaccessible() sizes its tables by the statecount, which
        // fsm_copy() takes before counting.
        fsm_count(pruned);
        pruned = fsm_coaccessible(pruned);
        // The initial state 0 keeps its lines iff it is coaccessible.
        bool empty{true};
        for (const fsm_state *line{pruned->states}; line->state_no != -1;
             ++line) {
          if (line->state_no == 0 &&
              (line->final_state == 1 || line->target != -1)) {
            empty = false;
            break;
          }
        }
        fsm_destroy(pruned);
        return empty;
      };
    }
    // As fsm_count() counts them, without updating the net.
    instance.size = [](const Fsm &net) {
      size_t states{0};
      size_t arcs{0};
      for (const fsm_state *line{net->states}; line->state_no != -1; ++line) {
        states = std::max(states, static_cast<size_t>(line->state_no) + 1);
        arcs += line->target != -1 ? 1 : 0;
      }
      return std::pair{states, arcs};
    };
    instance.write = [](const Fsm &net, std::ostream &out) {
      std::unordered_map<int, mata::Symbol> symbols{{0, mata::nft::EPSILON}};
      for (const sigma *entry{net->sigma}; entry != nullptr;
           entry = entry->next) {
        // 1 and 2 are foma's UNKNOWN and IDENTITY, which no operation here
        // introduces.
        if (entry->number > 2) {
          symbols.emplace(entry->number, std::stoul(entry->symbol));
        }
      }
      bench::PairTransducer pair{};
      for (const fsm_state *line{net->states}; line->state_no != -1; ++line) {
        const auto state{static_cast<size_t>(line->state_no)};
        pair.num_of_states = std::max(pair.num_of_states, state + 1);
        // A state's first line carries its flags.
        if (line == net->states || (line - 1)->state_no != line->state_no) {
          if (line->start_state == 1) {
            pair.initial.push_back(state);
          }
          if (line->final_state == 1) {
            pair.final.push_back(state);
          }
        }
        if (line->target != -1) {
          pair.transitions.push_back({state, symbols.at(line->in),
                                      symbols.at(line->out),
                                      static_cast<size_t>(line->target)});
        }
      }
      bench::write_mata_section(out, pair);
    };
    return instance;
  });
}
