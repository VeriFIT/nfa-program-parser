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
// - inter, determinize and minimize run on the arcs' pairs of labels encoded
//   into single labels (OpenFst's algorithms take acceptors); revert is
//   Reverse() and Invert(), mata's revert() swapping the tapes of every pair.
//
//   --normalize=no|yes  'yes' gives the results the form mata's have: the
//       languages of image, preimage, domain and range and the result of
//       concat without epsilon arcs (RmEpsilon(), which also trims), invert
//       trimmed (Connect()).
//   --compose=eager|lookahead|lazy  how compose, composeall, image and
//       preimage compose:
//       eager      Compose() with the right operand arc-sorted, as above.
//       lookahead  Compose() with label lookahead, as fstcompose does for an
//                  'olabel_lookahead' left operand: the left operand as a
//                  StdOLabelLookAheadFst (matcher-fst.h), the right one
//                  relabeled to its labels (LabelLookAheadRelabeler, which
//                  also arc-sorts it), composed with the filter Compose() picks
//                  for them, DefaultLookAhead<StdArc, MATCH_OUTPUT>'s
//                  (lookahead-filter.h: label lookahead, weight and label
//                  pushing), here given explicitly so that a fallback to the
//                  default filter fails. Only the shared tape is relabeled,
//                  which the composition does not keep.
//       lazy       compose and composeall only record the chain of operands.
//                  is_empty builds a fresh cascade of delayed ComposeFsts
//                  (default cache options; the right operands arc-sorted) at
//                  every call, so a repeated timed call does not reuse a warm
//                  cache, and searches it depth first up to the first final
//                  state: the work of the composition is timed as
//                  emptiness_check. 'states' and 'transitions' are the states
//                  and arcs that last search visited, not the size of the
//                  composition. --dump composes eagerly, untimed. Only load,
//                  compose, composeall and is_empty are supported; not with
//                  --normalize=yes or --optimize=yes.
//   --optimize=no|yes  'yes' replaces both operands of every composition
//       (each step of a fold, image, preimage) by an equivalent deterministic
//       minimal one, as foma's fsm_compose() (foma constructions.c) does with
//       fsm_minimize() (minimize.c): RmEpsilon() if it has arcs epsilon on
//       both tapes, then, as an acceptor over label pairs (EncodeMapper with
//       kEncodeLabels), Determinize() and Minimize(), decoded back.
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <fst/arcsort.h>
#include <fst/compose.h>
#include <fst/concat.h>
#include <fst/connect.h>
#include <fst/determinize.h>
#include <fst/dfs-visit.h>
#include <fst/encode.h>
#include <fst/intersect.h>
#include <fst/invert.h>
#include <fst/lookahead-filter.h>
#include <fst/lookahead-matcher.h>
#include <fst/matcher-fst.h>
#include <fst/minimize.h>
#include <fst/project.h>
#include <fst/reverse.h>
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

StdVectorFst to_fst(const bench::PairTransducer& pair, const bench::Labels& labels) {
	return bench::measure("construction", [&] {
		StdVectorFst result{};
		result.ReserveStates(static_cast<StateId>(pair.num_of_states) + (pair.initial.size() > 1 ? 1 : 0));
		for (size_t state{0}; state < pair.num_of_states; ++state) { result.AddState(); }
		for (const size_t state : pair.final) { result.SetFinal(static_cast<StateId>(state), Weight::One()); }
		for (const bench::PairTransducer::Transition& transition : pair.transitions) {
			result.AddArc(
				static_cast<StateId>(transition.source), StdArc{
															 static_cast<Label>(labels.label(transition.input)),
															 static_cast<Label>(labels.label(transition.output)),
															 Weight::One(), static_cast<StateId>(transition.target)
														 }
			);
		}
		if (pair.initial.size() == 1) {
			result.SetStart(static_cast<StateId>(pair.initial.front()));
		} else if (pair.initial.size() > 1) {
			const StateId start{result.AddState()};
			result.SetStart(start);
			for (const size_t state : pair.initial) {
				result.AddArc(start, StdArc{0, 0, Weight::One(), static_cast<StateId>(state)});
			}
		}
		return result;
	});
}

// OpenFst reports a failed operation by the kError property, not by an
// exception (it is built with -fno-exceptions).
StdVectorFst checked(StdVectorFst&& result, const char* operation) {
	if (result.Properties(fst::kError, false) != 0) {
		throw std::runtime_error(std::string{operation} + " failed in OpenFst");
	}
	return std::move(result);
}

StdVectorFst compose(const StdVectorFst& lhs, const StdVectorFst& rhs) {
	StdVectorFst result{};
	fst::Compose(lhs, fst::ArcSortFst<StdArc, fst::ILabelCompare<StdArc>>{rhs, fst::ILabelCompare<StdArc>{}}, &result);
	return checked(std::move(result), "compose");
}

// OpenFst's Intersect, Determinize and Minimize take acceptors. A transducer
// becomes one by encoding every arc's pair of labels into a single label
// (fst/encode.h, EncodeMapper with kEncodeLabels), which Determinize then
// treats as an ordinary symbol even when both labels are epsilon, exactly as
// mata's intersection/determinize/minimize read the pairs. One mapper encodes
// all the operands of an operation: copies of it share its table, so equal
// pairs get equal labels.
using PairEncoder = fst::EncodeMapper<StdArc>;

StdVectorFst encode_pairs(const StdVectorFst& nft, const PairEncoder& mapper) {
	StdVectorFst result{nft};
	PairEncoder encode{mapper};
	fst::Encode(&result, &encode);
	return result;
}

StdVectorFst decode_pairs(StdVectorFst&& encoded, const PairEncoder& mapper) {
	fst::Decode(&encoded, mapper);
	return std::move(encoded);
}

// Label lookahead composition, as compose.h's ComposeFst::CreateBase() sets
// it up for an 'olabel_lookahead' left operand.
StdVectorFst compose_lookahead(const StdVectorFst& lhs, const StdVectorFst& rhs) {
	const fst::StdOLabelLookAheadFst lookahead{lhs};
	StdVectorFst relabeled{rhs};
	fst::LabelLookAheadRelabeler<StdArc>::Relabel(&relabeled, lookahead, true);
	using LookAhead = fst::DefaultLookAhead<StdArc, fst::MATCH_OUTPUT>;
	fst::ComposeFstOptions<StdArc, LookAhead::FstMatcher, LookAhead::ComposeFilter> options{};
	options.gc_limit = 0; // As Compose(): only the last state is cached.
	StdVectorFst result{fst::ComposeFst<StdArc>{lookahead, relabeled, options}};
	fst::Connect(&result);
	return checked(std::move(result), "compose");
}

// The operand foma's fsm_compose() (foma constructions.c) composes after
// fsm_minimize() (minimize.c): deterministic and minimal as an automaton over
// label pairs. Epsilon is removed first: encoded, an arc epsilon on both tapes
// would be a label like any other.
StdVectorFst optimized(const StdVectorFst& nft) {
	StdVectorFst encoded{nft};
	if (encoded.Properties(fst::kEpsilons, true) != 0) { fst::RmEpsilon(&encoded); }
	fst::EncodeMapper<StdArc> encoder{fst::kEncodeLabels, fst::ENCODE};
	fst::Encode(&encoded, &encoder);
	StdVectorFst result{};
	fst::Determinize(encoded, &result);
	fst::Minimize(&result);
	fst::Decode(&result, encoder);
	return checked(std::move(result), "optimize");
}

using Composition = std::function<StdVectorFst(const StdVectorFst&, const StdVectorFst&)>;

Composition composition(bool lookahead, bool optimize) {
	StdVectorFst (*const base)(const StdVectorFst&, const StdVectorFst&){lookahead ? compose_lookahead : compose};
	if (!optimize) { return base; }
	return [base](const StdVectorFst& lhs, const StdVectorFst& rhs) { return base(optimized(lhs), optimized(rhs)); };
}

// Stops the DFS at the first final state it discovers; counts the states and
// arcs it visits.
template <class F> class FinalStateVisitor {
  public:
	explicit FinalStateVisitor(const F& fst) : fst_{fst} {}

	void InitVisit(const fst::Fst<StdArc>&) {}
	bool InitState(StateId state, StateId) {
		++states_;
		found_ = fst_.Final(state) != Weight::Zero();
		return !found_;
	}
	bool TreeArc(StateId, const StdArc&) { return visit_arc(); }
	bool BackArc(StateId, const StdArc&) { return visit_arc(); }
	bool ForwardOrCrossArc(StateId, const StdArc&) { return visit_arc(); }
	void FinishState(StateId, StateId, const StdArc*) {}
	void FinishVisit() {}

	bool found() const { return found_; }
	std::pair<size_t, size_t> visited() const { return {states_, arcs_}; }

  private:
	const F& fst_;
	bool found_{false};
	size_t states_{0};
	size_t arcs_{0};

	bool visit_arc() {
		++arcs_;
		return true;
	}
};

// OpenFst has no emptiness test. Connect() on a copy, or ShortestDistance(),
// would go through the whole FST; a DFS from the start state that stops at
// the first final state it reaches is the work of mata's is_lang_empty().
// With every weight One, a path to a final state is an accepted pair. Works
// on a delayed FST too, expanding only the states it visits.
template <class F> bool is_empty(const F& fst, std::pair<size_t, size_t>* visited = nullptr) {
	FinalStateVisitor<F> visitor{fst};
	fst::DfsVisit(fst, &visitor, fst::AnyArcFilter<StdArc>{}, true);
	if (visited != nullptr) { *visited = visitor.visited(); }
	return !visitor.found();
}

// Writes @p nft in mata's symbols (bench::write_mata_section()).
void write_fst(const StdVectorFst& nft, const bench::Labels& labels, std::ostream& out) {
	const auto symbol = [&](Label label) { return label == 0 ? mata::nft::EPSILON : labels.symbol(label); };
	bench::PairTransducer pair{};
	pair.num_of_states = static_cast<size_t>(nft.NumStates());
	if (nft.Start() != fst::kNoStateId) { pair.initial.push_back(static_cast<size_t>(nft.Start())); }
	for (StateId state{0}; state < nft.NumStates(); ++state) {
		if (nft.Final(state) != Weight::Zero()) { pair.final.push_back(static_cast<size_t>(state)); }
		for (fst::ArcIterator<StdVectorFst> arcs{nft, state}; !arcs.Done(); arcs.Next()) {
			const StdArc& arc{arcs.Value()};
			pair.transitions.push_back(
				{static_cast<size_t>(state), symbol(arc.ilabel), symbol(arc.olabel), static_cast<size_t>(arc.nextstate)}
			);
		}
	}
	bench::write_mata_section(out, pair);
}

// A composition --compose=lazy has not done: of the operands, in order; a
// loaded transducer is the only operand of its cascade.
struct Cascade {
	std::vector<std::shared_ptr<const StdVectorFst>> operands{};
	// The states and arcs the last is_cascade_empty() of this cascade visited.
	mutable std::pair<size_t, size_t> visited{};
};

bool is_cascade_empty(const Cascade& cascade) {
	const auto& operands{cascade.operands};
	if (operands.size() == 1) { return is_empty(*operands.front(), &cascade.visited); }
	using Sorted = fst::ArcSortFst<StdArc, fst::ILabelCompare<StdArc>>;
	auto composed{
		std::make_unique<fst::ComposeFst<StdArc>>(*operands[0], Sorted{*operands[1], fst::ILabelCompare<StdArc>{}})
	};
	for (size_t i{2}; i < operands.size(); ++i) {
		// The new ComposeFst shares the previous one's implementation.
		composed =
			std::make_unique<fst::ComposeFst<StdArc>>(*composed, Sorted{*operands[i], fst::ILabelCompare<StdArc>{}});
	}
	const bool empty{is_empty(*composed, &cascade.visited)};
	if (composed->Properties(fst::kError, false) != 0) { throw std::runtime_error("compose failed in OpenFst"); }
	return empty;
}

NftInstance<Cascade> lazy_instance(bench::Args& args) {
	args.option("compose", "eager"); // main() has read it.
	for (const std::string option : {"normalize", "optimize"}) {
		const std::string value{args.option(option, "no")};
		if (value != "no") { throw std::invalid_argument("--" + option + "=" + value + " with --compose=lazy"); }
	}
	auto labels{std::make_shared<std::optional<bench::Labels>>()};

	NftInstance<Cascade> instance{};
	instance.load = [load = bench::load_through_pairs(to_fst, labels)](const std::vector<std::string>& files) {
		std::vector<Cascade> result{};
		for (StdVectorFst& nft : load(files)) {
			result.push_back(Cascade{{std::make_shared<const StdVectorFst>(std::move(nft))}});
		}
		return result;
	};
	instance.compose = [](const Cascade& lhs, const Cascade& rhs) {
		Cascade result{lhs.operands};
		result.operands.insert(result.operands.end(), rhs.operands.begin(), rhs.operands.end());
		return result;
	};
	instance.compose_all = [](std::span<const Cascade> operands) {
		Cascade result{};
		for (const Cascade& operand : operands) {
			result.operands.insert(result.operands.end(), operand.operands.begin(), operand.operands.end());
		}
		return result;
	};
	instance.is_empty = is_cascade_empty;
	instance.size = [](const Cascade& cascade) { return cascade.visited; };
	instance.write = [labels](const Cascade& cascade, std::ostream& out) {
		const auto& operands{cascade.operands};
		if (operands.size() == 1) {
			write_fst(*operands.front(), labels->value(), out);
			return;
		}
		StdVectorFst composed{compose(*operands[0], *operands[1])};
		for (size_t i{2}; i < operands.size(); ++i) { composed = compose(composed, *operands[i]); }
		write_fst(composed, labels->value(), out);
	};
	return instance;
}

} // namespace

int main(int argc, char** argv) {
	// A lazy composition is another transducer type, so main() reads --compose
	// before the interpreter parses the options.
	if (argc >= 2 && bench::Args{argc - 1, argv + 1}.option("compose", "eager") == "lazy") {
		return nft_interpreter_main<Cascade>(argc, argv, lazy_instance);
	}
	return nft_interpreter_main<StdVectorFst>(argc, argv, [](bench::Args& args) {
		const std::string normalize{args.option("normalize", "no")};
		if (normalize != "no" && normalize != "yes") { throw std::invalid_argument("--normalize=" + normalize); }
		const std::string compose_mode{args.option("compose", "eager")};
		if (compose_mode != "eager" && compose_mode != "lookahead") {
			throw std::invalid_argument("--compose=" + compose_mode);
		}
		const std::string optimize{args.option("optimize", "no")};
		if (optimize != "no" && optimize != "yes") { throw std::invalid_argument("--optimize=" + optimize); }
		const Composition composed{composition(compose_mode == "lookahead", optimize == "yes")};
		// With --normalize=yes, an operation whose mata result is trimmed and has
		// no epsilon transitions removes epsilon from its result too, which
		// RmEpsilon() connects (trims) after.
		const auto normal = [normalize](StdVectorFst&& result) {
			if (normalize == "yes") { fst::RmEpsilon(&result); }
			return std::move(result);
		};
		auto labels{std::make_shared<std::optional<bench::Labels>>()};

		NftInstance<StdVectorFst> instance{};
		instance.load = bench::load_through_pairs(to_fst, labels);
		instance.compose = composed;
		instance.image = [normal, composed](const StdVectorFst& language, const StdVectorFst& transducer) {
			StdVectorFst result{composed(language, transducer)};
			fst::Project(&result, fst::ProjectType::OUTPUT);
			return normal(std::move(result));
		};
		instance.preimage = [normal, composed](const StdVectorFst& transducer, const StdVectorFst& language) {
			StdVectorFst result{composed(transducer, language)};
			fst::Project(&result, fst::ProjectType::INPUT);
			return normal(std::move(result));
		};
		instance.domain = [normal](const StdVectorFst& nft) {
			StdVectorFst result{};
			fst::Project(nft, &result, fst::ProjectType::INPUT);
			return normal(checked(std::move(result), "domain"));
		};
		instance.range = [normal](const StdVectorFst& nft) {
			StdVectorFst result{};
			fst::Project(nft, &result, fst::ProjectType::OUTPUT);
			return normal(checked(std::move(result), "range"));
		};
		instance.invert = [normalize](const StdVectorFst& nft) {
			StdVectorFst result{};
			fst::Invert(nft, &result);
			if (normalize == "yes") { fst::Connect(&result); }
			return checked(std::move(result), "invert");
		};
		instance.trim = [](const StdVectorFst& nft) {
			StdVectorFst result{nft};
			fst::Connect(&result);
			return result;
		};
		instance.uni = [](const StdVectorFst& lhs, const StdVectorFst& rhs) {
			StdVectorFst result{lhs};
			fst::Union(&result, rhs);
			// OpenFst 1.8.5's Union() gives a left operand that has states but no
			// start state the right one's start state unshifted, a left state.
			if (lhs.Start() == fst::kNoStateId && rhs.Start() != fst::kNoStateId) {
				result.SetStart(rhs.Start() + lhs.NumStates());
			}
			return checked(std::move(result), "union");
		};
		instance.concat = [normal](const StdVectorFst& lhs, const StdVectorFst& rhs) {
			StdVectorFst result{lhs};
			fst::Concat(&result, rhs);
			return normal(checked(std::move(result), "concat"));
		};
		instance.intersection = [](const StdVectorFst& lhs, const StdVectorFst& rhs) {
			PairEncoder encoder{fst::kEncodeLabels};
			const StdVectorFst encoded_lhs{encode_pairs(lhs, encoder)};
			const StdVectorFst encoded_rhs{encode_pairs(rhs, encoder)};
			StdVectorFst result{};
			// Intersect needs one operand sorted by input label, as Compose does.
			fst::Intersect(
				encoded_lhs,
				fst::ArcSortFst<StdArc, fst::ILabelCompare<StdArc>>{encoded_rhs, fst::ILabelCompare<StdArc>{}}, &result
			);
			return decode_pairs(checked(std::move(result), "inter"), encoder);
		};
		// Reverse() alone would reverse the sequence of pairs but keep each pair's
		// input on the input tape; mata's revert() reverses the flattened word,
		// which swaps the tapes of every pair too. Invert() restores that.
		instance.revert = [](const StdVectorFst& nft) {
			StdVectorFst result{};
			fst::Reverse(nft, &result);
			fst::Invert(&result);
			return checked(std::move(result), "revert");
		};
		instance.determinize = [](const StdVectorFst& nft) {
			PairEncoder encoder{fst::kEncodeLabels};
			StdVectorFst result{};
			fst::Determinize(encode_pairs(nft, encoder), &result);
			return decode_pairs(checked(std::move(result), "determinize"), encoder);
		};
		// Minimal deterministic, as mata's minimize(): Minimize() on a
		// non-deterministic input would not give the minimal one.
		instance.minimize = [](const StdVectorFst& nft) {
			PairEncoder encoder{fst::kEncodeLabels};
			StdVectorFst result{};
			fst::Determinize(encode_pairs(nft, encoder), &result);
			fst::Minimize(&result);
			return decode_pairs(checked(std::move(result), "minimize"), encoder);
		};
		instance.is_empty = [](const StdVectorFst& nft) { return is_empty(nft); };
		instance.size = [](const StdVectorFst& nft) {
			size_t arcs{0};
			for (StateId state{0}; state < nft.NumStates(); ++state) { arcs += nft.NumArcs(state); }
			return std::pair{static_cast<size_t>(nft.NumStates()), arcs};
		};
		instance.write = [labels](const StdVectorFst& nft, std::ostream& out) { write_fst(nft, labels->value(), out); };
		return instance;
	});
}
