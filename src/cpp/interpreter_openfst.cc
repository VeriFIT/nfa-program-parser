// The NFT interpreter (interpreter/nft_interpreter.h) on OpenFst's
// StdVectorFst: the transducers of the '.mata' files, read by libmata, as FSTs
// over the tropical semiring whose weights are all One, so that a path's
// weight is never Zero and an FST accepts exactly the pairs of its paths. The
// labels are bench::Labels, 0 being epsilon on its tape. A language is an
// identity transducer, an acceptor in OpenFst's terms.
//
// Where the work differs from mata's:
// - An NFT of several initial states gets a new start state with epsilon arcs
//   to them, OpenFst's FSTs having one start state.
// - compose sorts the arcs of its right operand by input label lazily, through
//   a delayed ArcSortFst, as only the states the composition reaches need it;
//   mata needs no sorted input. Compose() connects (trims) its result by
//   default (ComposeOptions::connect), as mata's compose() trims it.
// - image / preimage compose and then project in place; mata's apply() takes
//   the language as an NFA and projects out the applied level as it composes.
// - domain / range / invert relabel the arcs and keep the epsilon arcs
//   (Project(), Invert()); no epsilon removal or trimming.
// - union adds an epsilon arc (or a new start state with two) to the operands'
//   start states, where mata's union_nondet() unites the initial states;
//   concat adds epsilon arcs from the final states of the left operand.
//
//   --normalize=no|yes  'yes' gives the results the form mata's have: the
//       languages of image, preimage, domain and range and the result of
//       concat without epsilon arcs (RmEpsilon(), which also trims), invert
//       trimmed (Connect()).
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <fst/arcsort.h>
#include <fst/compose.h>
#include <fst/concat.h>
#include <fst/connect.h>
#include <fst/dfs-visit.h>
#include <fst/invert.h>
#include <fst/project.h>
#include <fst/rmepsilon.h>
#include <fst/union.h>
#include <fst/vector-fst.h>

#include "interpreter/nft_interpreter.h"
#include "utils/args.hh"
#include "utils/bench.hh"
#include "utils/nft_load.hh"

using fst::StdArc;
using fst::StdVectorFst;
using Weight = StdArc::Weight;
using StateId = StdArc::StateId;
using Label = StdArc::Label;

namespace {

StdVectorFst to_fst(const bench::PairTransducer &pair,
                    const bench::Labels &labels) {
  return bench::measure("construction", [&] {
    StdVectorFst result{};
    result.ReserveStates(static_cast<StateId>(pair.num_of_states) +
                         (pair.initial.size() > 1 ? 1 : 0));
    for (size_t state{0}; state < pair.num_of_states; ++state) {
      result.AddState();
    }
    for (const size_t state : pair.final) {
      result.SetFinal(static_cast<StateId>(state), Weight::One());
    }
    for (const bench::PairTransducer::Transition &transition :
         pair.transitions) {
      result.AddArc(static_cast<StateId>(transition.source),
                    StdArc{static_cast<Label>(labels.label(transition.input)),
                           static_cast<Label>(labels.label(transition.output)),
                           Weight::One(),
                           static_cast<StateId>(transition.target)});
    }
    if (pair.initial.size() == 1) {
      result.SetStart(static_cast<StateId>(pair.initial.front()));
    } else if (pair.initial.size() > 1) {
      const StateId start{result.AddState()};
      result.SetStart(start);
      for (const size_t state : pair.initial) {
        result.AddArc(start, StdArc{0, 0, Weight::One(),
                                    static_cast<StateId>(state)});
      }
    }
    return result;
  });
}

// OpenFst reports a failed operation by the kError property, not by an
// exception (it is built with -fno-exceptions).
StdVectorFst checked(StdVectorFst &&result, const char *operation) {
  if (result.Properties(fst::kError, false) != 0) {
    throw std::runtime_error(std::string{operation} + " failed in OpenFst");
  }
  return std::move(result);
}

StdVectorFst compose(const StdVectorFst &lhs, const StdVectorFst &rhs) {
  StdVectorFst result{};
  fst::Compose(lhs,
               fst::ArcSortFst<StdArc, fst::ILabelCompare<StdArc>>{
                   rhs, fst::ILabelCompare<StdArc>{}},
               &result);
  return checked(std::move(result), "compose");
}

// Stops the DFS at the first final state it discovers.
class FinalStateVisitor {
public:
  explicit FinalStateVisitor(const StdVectorFst &fst) : fst_{fst} {}

  void InitVisit(const fst::Fst<StdArc> &) {}
  bool InitState(StateId state, StateId) {
    found_ = fst_.Final(state) != Weight::Zero();
    return !found_;
  }
  bool TreeArc(StateId, const StdArc &) { return true; }
  bool BackArc(StateId, const StdArc &) { return true; }
  bool ForwardOrCrossArc(StateId, const StdArc &) { return true; }
  void FinishState(StateId, StateId, const StdArc *) {}
  void FinishVisit() {}

  bool found() const { return found_; }

private:
  const StdVectorFst &fst_;
  bool found_{false};
};

} // namespace

int main(int argc, char **argv) {
  return nft_interpreter_main<StdVectorFst>(argc, argv, [](bench::Args &args) {
    const std::string normalize{args.option("normalize", "no")};
    if (normalize != "no" && normalize != "yes") {
      throw std::invalid_argument("--normalize=" + normalize);
    }
    // With --normalize=yes, an operation whose mata result is trimmed and has
    // no epsilon transitions removes epsilon from its result too, which
    // RmEpsilon() connects (trims) after.
    const auto normal = [normalize](StdVectorFst &&result) {
      if (normalize == "yes") {
        fst::RmEpsilon(&result);
      }
      return std::move(result);
    };
    auto labels{std::make_shared<std::optional<bench::Labels>>()};

    NftInstance<StdVectorFst> instance{};
    instance.load = bench::load_through_pairs(to_fst, labels);
    instance.compose = compose;
    instance.image = [normal](const StdVectorFst &language,
                              const StdVectorFst &transducer) {
      StdVectorFst result{compose(language, transducer)};
      fst::Project(&result, fst::ProjectType::OUTPUT);
      return normal(std::move(result));
    };
    instance.preimage = [normal](const StdVectorFst &transducer,
                                 const StdVectorFst &language) {
      StdVectorFst result{compose(transducer, language)};
      fst::Project(&result, fst::ProjectType::INPUT);
      return normal(std::move(result));
    };
    instance.domain = [normal](const StdVectorFst &nft) {
      StdVectorFst result{};
      fst::Project(nft, &result, fst::ProjectType::INPUT);
      return normal(checked(std::move(result), "domain"));
    };
    instance.range = [normal](const StdVectorFst &nft) {
      StdVectorFst result{};
      fst::Project(nft, &result, fst::ProjectType::OUTPUT);
      return normal(checked(std::move(result), "range"));
    };
    instance.invert = [normalize](const StdVectorFst &nft) {
      StdVectorFst result{};
      fst::Invert(nft, &result);
      if (normalize == "yes") {
        fst::Connect(&result);
      }
      return checked(std::move(result), "invert");
    };
    instance.trim = [](const StdVectorFst &nft) {
      StdVectorFst result{nft};
      fst::Connect(&result);
      return result;
    };
    instance.uni = [](const StdVectorFst &lhs, const StdVectorFst &rhs) {
      StdVectorFst result{lhs};
      fst::Union(&result, rhs);
      // OpenFst 1.8.5's Union() gives a left operand that has states but no
      // start state the right one's start state unshifted, a left state.
      if (lhs.Start() == fst::kNoStateId && rhs.Start() != fst::kNoStateId) {
        result.SetStart(rhs.Start() + lhs.NumStates());
      }
      return checked(std::move(result), "union");
    };
    instance.concat = [normal](const StdVectorFst &lhs,
                               const StdVectorFst &rhs) {
      StdVectorFst result{lhs};
      fst::Concat(&result, rhs);
      return normal(checked(std::move(result), "concat"));
    };
    // OpenFst has no emptiness test. Connect() on a copy, or
    // ShortestDistance(), would go through the whole FST; a DFS from the start
    // state that stops at the first final state it reaches is the work of
    // mata's is_lang_empty(). With every weight One, a path to a final state is
    // an accepted pair.
    instance.is_empty = [](const StdVectorFst &nft) {
      FinalStateVisitor visitor{nft};
      fst::DfsVisit(nft, &visitor, fst::AnyArcFilter<StdArc>{}, true);
      return !visitor.found();
    };
    instance.size = [](const StdVectorFst &nft) {
      size_t arcs{0};
      for (StateId state{0}; state < nft.NumStates(); ++state) {
        arcs += nft.NumArcs(state);
      }
      return std::pair{static_cast<size_t>(nft.NumStates()), arcs};
    };
    instance.write = [labels](const StdVectorFst &nft, std::ostream &out) {
      const auto symbol = [&](Label label) {
        return label == 0 ? mata::nft::EPSILON : labels->value().symbol(label);
      };
      bench::PairTransducer pair{};
      pair.num_of_states = static_cast<size_t>(nft.NumStates());
      if (nft.Start() != fst::kNoStateId) {
        pair.initial.push_back(static_cast<size_t>(nft.Start()));
      }
      for (StateId state{0}; state < nft.NumStates(); ++state) {
        if (nft.Final(state) != Weight::Zero()) {
          pair.final.push_back(static_cast<size_t>(state));
        }
        for (fst::ArcIterator<StdVectorFst> arcs{nft, state}; !arcs.Done();
             arcs.Next()) {
          const StdArc &arc{arcs.Value()};
          pair.transitions.push_back(
              {static_cast<size_t>(state), symbol(arc.ilabel),
               symbol(arc.olabel), static_cast<size_t>(arc.nextstate)});
        }
      }
      bench::write_mata_section(out, pair);
    };
    return instance;
  });
}
