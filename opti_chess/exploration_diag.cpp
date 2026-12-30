// GrogrosZero search implementation (declarations and Node/ChildLink in exploration.h).
//  - Node::grogros_zero: iteration loop. Each iteration either expands one unexplored legal move
//    (explore_new_move: new child + bounded quiescence on the leaf) or descends into a child chosen
//    by pick_random_child (explore_random_child), then backs the value up (backup_value).
//  - Node::quiescence: negamax with stand-pat and alpha-beta bounds, probes/stores the TT (zobrist.h).
//    Its alpha/beta and return value are side-to-move; Evaluation::_value is white-positive.
//  - Repetitions are path-local: a PositionHistory is pushed/popped along the descent and passed
//    down; a repeated position scores as a draw for that path only. That value goes up in a
//    BackupResult and is never stored in a shared node.
//  - DAG mode (g_tt_node_dag): nodes shared through node_map; refresh_graph_values periodically
//    re-solves the reachable graph with solve_graph_game (graph_game.h), infinite play = draw.
//  - Search feature globals (g_search_*, g_selective_deepening, g_forced_every, ...) are initialised
//    below from OPTI_* environment variables (OPTI_VALUE_PROP, OPTI_SOLVER, OPTI_SERIALIZE, ...):
//    full list and defaults in docs/ENVIRONMENT.md. The code defaults win over stale comments here.
//  - prune_full_arenas / recycle_detached_node free nodes back to the pools when they are full.
// See also: exploration.h, graph_game.h, zobrist.cpp, eval_core.cpp, opti_chess/ALGORITHMS.md.

#include "exploration.h"
#include "useful_functions.h"
#include "zobrist.h"
#include "graph_game.h"
#include <cmath>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>

#ifdef _WIN32
// Diagnostic-only SEH probe: walks _children without dying if the map memory
// was stomped by an upstream corruption. Returns -1 when the walk faults.
static int probe_fully_explored_count(const Node* n) {
	// Phase 6: manual lock/unlock (no RAII object: __try forbids unwinding).
	if (g_shared_tree) const_cast<Node*>(n)->lock_node();
	int r = -2;
	__try {
		int c = 0;
		for (auto const& [_, cl] : n->_children)
			if (cl._node != nullptr && cl._node->_fully_explored)
				c++;
		r = c;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) { r = -1; }
	if (g_shared_tree) const_cast<Node*>(n)->unlock_node();
	return r;
}
#endif

// Search feature toggles (see exploration.h) - self-play A/B testing
// Search feature toggles. DEFAULTS = legacy behaviour: A/B selfplay matches
// (fresh AND persistent trees, 8-12 games x 2000 iters) scored every
// combination of these features BELOW legacy - best combo 37.5%, worst 0%
// (b1b54ac data). Re-enable individually after a winning match only.
// Value propagation ON by default since 2026-10-15 (after the repetition fix):
// NODES-500 4052 -> 4070 (b=61 c=79, chi2 2.1, not significant) and the Fine #70
// ladder steps 8/8/3p1k2/p2P1p2/P2P1P1K/8/8/8 w and 8/4k3/3p4/p2P1p2/P2P1P2/6K1/8/8 w
// solved in 500 iterations instead of 45k / 87k. OPTI_VALUE_PROP=0 restores legacy.
bool g_search_value_propagation = [] { const char* e = getenv("OPTI_VALUE_PROP"); return !(e && e[0] == '0'); }();
bool g_search_trust_prior = (getenv("OPTI_TRUST_PRIOR") != nullptr);        // Bayesian prior: re-gate post-fix
// Quiescence: quiet checks only while depth >= this (see Node::quiescence)
int g_qcheck_min_depth = [] { const char* e = getenv("OPTI_QCHECK_MIN_DEPTH"); return e ? atoi(e) : 8; }();
// MCTS-Solver (see exploration.h), off by default
bool g_mcts_solver = [] { const char* e = getenv("OPTI_SOLVER"); return e && e[0] == '1'; }();
// Node of the outermost grogros_zero frame: a proven root keeps answering
// (its iterations still count), only proven nodes below it are frozen
thread_local Node* g_solver_root = nullptr;
long long g_parent_ref_drops = 0; // read by cli diagnostics; no writer since OPTI_DAG_PROPAGATE was removed (always 0)
// Stand-pat of a partially explored node in the MCTS backup. 0 (default):
// against the node's current backed-up value (a ratchet) while some child is
// not fully explored. 1: against the static evaluation, only while some legal
// move has no child yet. 2: never (best explored child only).
int g_standpat_mode = [] { const char* e = getenv("OPTI_STANDPAT_MODE"); return e ? atoi(e) : 0; }();
// Exact DAG refresh: see refresh_graph_values.
// OPTI_DAG_EXACT_EVERY = iterations between refreshes (0 = max(DAG_REFRESH_MIN, reach / 32)).
int g_dag_exact_every = [] { const char* e = getenv("OPTI_DAG_EXACT_EVERY"); return e ? atoi(e) : 0; }();
constexpr int DAG_REFRESH_MIN = 256;
// Fixed on small graphs (docs/DAG-ANALYSIS-2212.md section 5), growing with the graph so the
// amortised cost stays about 32 nodes per iteration
int dag_refresh_period(long long last_reach) {
	return g_dag_exact_every > 0 ? g_dag_exact_every : (int)max((long long)DAG_REFRESH_MIN, last_reach / 32);
}
// Near the 50-move rule the value depends on the clock: no sharing across clocks there
constexpr int DAG_CLOCK_SPLIT = 70;
inline uint64_t dag_key(const Board& b) {
	return b._zobrist_key ^ (b._half_moves_count >= DAG_CLOCK_SPLIT ? (uint64_t)(b._half_moves_count + 1) * 0xD6E8FEB86659FD93ULL : 0);
}
// Out-of-line access for the tests
uint64_t dag_key_of(const Board& b) { return dag_key(b); }
uint32_t q_path_draws_count();

// Hard time deadline (see exploration.h). Sample counter is file-local.
std::atomic<clock_t> g_search_deadline{0};
std::atomic<bool> g_search_abort{false};
thread_local unsigned g_qclock_check = 0;
bool g_search_avg_cap = (getenv("OPTI_AVG_CAP") != nullptr);            // cap softmax suppression: re-gate post-fix
// Root choice (docs/ROOT-CHOICE.md, gated NODES-500 and NODES-2000). Env value 0
// restores the former behaviour.
// OPTI_ROOT_ROBUST=f: the played move is the best-valued child among those with
// at least f * (visits of the most visited child).
static const double g_root_robust_frac = [] { const char* e = getenv("OPTI_ROOT_ROBUST"); return e ? atof(e) : 0.5; }();
// OPTI_AVG_FLOOR=x: floor of the (1 - max_avg_score) normaliser of the WDL term in
// get_node_score, so two winning moves are not separated by exp(-10) for a small WDL gap.
static const double g_avg_norm_floor = [] { const char* e = getenv("OPTI_AVG_FLOOR"); return e ? atof(e) : 0.25; }();

bool g_adaptive_quiescence = (getenv("OPTI_ADAPTIVE") != nullptr);
bool g_selective_deepening = (getenv("OPTI_NO_SELECTIVE") == nullptr); // selective 212/2000 is new baseline (disable with OPTI_NO_SELECTIVE=1)
int g_selective_tail_depth = (getenv("OPTI_SEL_TAIL") != nullptr) ? atoi(getenv("OPTI_SEL_TAIL")) : 10;
int g_selective_mid_depth = (getenv("OPTI_SEL_MID") != nullptr) ? atoi(getenv("OPTI_SEL_MID")) : 10;
int g_check_extension = (getenv("OPTI_CHECK_EXT") != nullptr) ? atoi(getenv("OPTI_CHECK_EXT")) : 0;
int g_forced_every = (getenv("OPTI_FORCED_EVERY") != nullptr) ? atoi(getenv("OPTI_FORCED_EVERY")) : (1 << 30);
std::atomic<long long> g_forced_fired{0};
bool g_shared_tree = false;
bool g_game_threefold = false;

// Quiescence exit-path census (Phase 7a): where do the 8.8x nodes go?
// Plain statics (single-threaded search). Dumped via dump_qstats().
struct QStats {
	long long entries = 0;
	long long terminal = 0;
	long long tt_cutoff = 0;
	long long emergency = 0;
	long long depth_out = 0;
	long long beta1 = 0;
	long long beta2 = 0;
	long long normal = 0;
	long long abort = 0;
	long long buffer_full = 0;
	long long moves_looped = 0;
	long long moves_pruned_depth = 0;
	long long moves_pruned_delta = 0;
	long long static_evals = 0;
};
thread_local QStats g_qstats;
thread_local long long t_dbg_descents = 0; // TEMPORARY share accounting probe
// Census compiled in but zero-cost when OPTI_QSTATS is unset (single
// predictable branch per site; ~10M calls).
const bool g_qstats_on = (getenv("OPTI_QSTATS") != nullptr);
// SHARED_TRACE: shared-tree loop trace on stderr (read once, not per iteration)
const bool g_shared_trace = (getenv("SHARED_TRACE") != nullptr);
#define QCOUNT(f) do { if (g_qstats_on) g_qstats.f++; } while (0)
// Phase 7a time split (seconds, steady_clock): static eval vs node init
// (movegen+flags+sort) vs everything else (derived).
thread_local double g_t_qeval = 0.0;
thread_local double g_t_qinit = 0.0;
void dump_qstats() {
	if (getenv("OPTI_QSTATS") == nullptr) return;
	cout << "QSTATS entries=" << g_qstats.entries
		<< " terminal=" << g_qstats.terminal << " tt=" << g_qstats.tt_cutoff
		<< " emergency=" << g_qstats.emergency << " depthout=" << g_qstats.depth_out
		<< " beta1=" << g_qstats.beta1 << " beta2=" << g_qstats.beta2
		<< " normal=" << g_qstats.normal << " abort=" << g_qstats.abort
		<< " buffull=" << g_qstats.buffer_full << " looped=" << g_qstats.moves_looped
		<< " pruned=" << g_qstats.moves_pruned_depth << " delta=" << g_qstats.moves_pruned_delta << " statics=" << g_qstats.static_evals << endl;
	cout << "QSTATS-TIME qeval_s=" << g_t_qeval << " qinit_s=" << g_t_qinit
		<< " king_safety_s=" << g_t_king_safety_s << " mobility_s=" << g_t_mobility_s
		<< " matpos_s=" << g_t_matpos_s << " pawns_s=" << g_t_pawns_s
		<< " endgame_s=" << g_t_endgame_s << endl;
	cout << "QSTATS-KS hits=" << g_ks_hits << " miss=" << g_ks_miss << " clears=" << g_ks_clears << endl;
	cout << "QSTATS-KSSUB power_s=" << g_t_ks_power_s << " maps_s=" << g_t_ks_maps_s << " misc_s=" << g_t_ks_misc_s << endl;
}

namespace {

	constexpr uint8_t search_repetition_limit = 2; // Search: twofold, root included — a repeat (2nd occurrence) scores draw instantly. Game declaration stays threefold (FIDE) in the game flow.

// #11 Plan B - DISPLAY cutoff threshold (get_exploration_variants /
// get_main_depth), decoupled from search pruning. search_repetition_limit
// (twofold, aggressive) would truncate the PV at the 2nd occurrence -> in
// endgames king manoeuvres loop back within ~2-3 moves and the main line is
// cut very early even when the real line is long. Display runs up to the
// REAL draw (threefold = FIDE rule); still bounds genuine cycles well
// before the max_depth=500 cap. Applied under DAG only (see usage).
constexpr uint8_t display_repetition_limit = 3;

// Count of path-local repetition draws met by quiescence on this thread. A node
// compares it at entry and before its TT stores: a change means a score below
// depends on the path history (graph history interaction), so it is not stored.
thread_local uint32_t g_q_path_draws = 0;

// Mate values are distances from their own position (value_from_child, board.h), hence stored as they
// are in the table. The same step for the scores of the quiescence (point of view of the side to move):
// a child's score seen from its parent, and a bound of the parent handed to the child.
inline int score_from_child(int score) {
	return score > 0 ? value_from_child(score, true) : score;
}
inline int bound_to_child(int bound) {
	return 10LL * bound > mate_value && bound < mate_value ? bound + mate_ply : bound;
}
inline Evaluation evaluation_from_child(Evaluation e, bool white_moves) {
	e._value = value_from_child(e._value, white_moves);
	return e;
}

// #11 Plan A - scalar TT in the main search.
// QDEPTH_BAND: shifts every MCTS write-back depth above the quiescence band
// (quiescence depth <= _quiescence_depth, ~10). Depth-preferred replacement
// (zobrist.cpp:113) therefore always keeps a refined entry rather than a
// quiescence leaf, and the reuse gate can require a genuine refined subtree.
//
constexpr int QDEPTH_BAND = 256;
// MIN_REUSE_LOG2: only reuse entries representing >= 2^N refined nodes (never
// a bare quiescence leaf). Tunable at the gate.
constexpr int MIN_REUSE_LOG2 = 4;

// Integer log2 of (nodes+1), bounded. No float (hot-path friendly, MSVC).
inline int tt_writeback_depth(int nodes) {
	int v = (nodes > 0 ? nodes : 0) + 1; // Negative nodes = upstream bug: degrade cleanly (depth = QDEPTH_BAND)
	int log2v = 0;
	while (v > 1) { v >>= 1; ++log2v; }
	return QDEPTH_BAND + log2v;
}

// Keeps the derived fields of an Evaluation consistent when _value comes from
// the TT. EXACT factorisation of the quiescence cutoff block (#1 v2 / #14):
// _value is assumed already set (white-relative). Force _uncertainty=0 (a
// trustworthy TT value must not be filtered by static uncertainty), reset
// _winnable_* by sign on mate (avoids scaling a huge mate score; outside mate
// _winnable_* are kept, being a property of the position), then re-derive
// _wdl / _avg_score from _value. tt_uncertainty is the real uncertainty of the
// value, kept for Evaluation::shown(): without it the user saw an ordinary value
// as a certain result (-4 cp with WDL 0/995/4).
inline void tt_fixup_derived(Evaluation& e, uint8_t tt_uncertainty) {
	e._tt_uncertainty = tt_uncertainty;
	e._uncertainty = 0.0f;
	if (10 * abs(e._value) > mate_value) {
		e._winnable_white = e._value > 0 ? 1.0f : 0.0f;
		e._winnable_black = e._value < 0 ? 1.0f : 0.0f;
	}
	e.get_WDL();
	e.get_average_score();
}

// Phase 6: consistent evaluation snapshot. Under the shared tree, several
// threads write _deep_evaluation (quiescence/backup/TT-fixup on shared nodes)
// while others read value+avg+wdl together: a plain struct copy can mix
// vintages (torn verdicts — e.g. mate-scale value with a 0.5 avg, or NaN
// avg with stale value), silently corrupting scheduling and backup.
// Snapshot the single-word inputs and DERIVE wdl/avg purely: always a valid
// verdict on near-current inputs. In legacy sequential code the derived
// triple provably equals the stored one (every stored avg was derived from
// these same inputs by the same functions), so N=1 is bit-identical.
inline Evaluation deep_snapshot(const Node* node) {
	Evaluation e;
	e._value = node->_deep_evaluation._value;
	e._uncertainty = node->_deep_evaluation._uncertainty;
	e._winnable_white = node->_deep_evaluation._winnable_white;
	e._winnable_black = node->_deep_evaluation._winnable_black;
	e._evaluated = node->_deep_evaluation._evaluated;
	if (e._evaluated) {
		e.get_WDL();
		e.get_average_score();
	}
	return e;
}

// Prefilter of the search history: counts the keys of its positions by their low bits.
// Slot 0 = position not in the history, no hash lookup (most children, every node).
// Valid for the history of the running search root only (g_history_filter_owner).
constexpr size_t HISTORY_FILTER_SIZE = 1024;
thread_local uint16_t g_history_filter[HISTORY_FILTER_SIZE] = {};
thread_local const PositionHistory* g_history_filter_owner = nullptr;

inline void history_filter_start(const PositionHistory& history) {
	std::fill(std::begin(g_history_filter), std::end(g_history_filter), (uint16_t)0);
	for (auto const& [key, count] : history)
		g_history_filter[key % HISTORY_FILTER_SIZE]++;
	g_history_filter_owner = &history;
}

uint8_t position_history_count(const PositionHistory& path_history, Board& board) {
	// _zobrist_key is already maintained incrementally by make_move()
	if (&path_history == g_history_filter_owner && g_history_filter[board._zobrist_key % HISTORY_FILTER_SIZE] == 0)
		return 0;
	const auto it = path_history.find(board._zobrist_key);
	return it == path_history.end() ? 0 : it->second;
}

} // namespace
uint32_t q_path_draws_count() { return g_q_path_draws; }

// The repetition state is path-local: it depends on the exact move sequence that led to
// the current node, so it must stay outside Node/Board state if we want transpositions later.
void ensure_position_in_history(PositionHistory& path_history, Board& board) {
	// _zobrist_key is already maintained incrementally by make_move()
	path_history.try_emplace(board._zobrist_key, 1);
}

void record_position_in_history(PositionHistory& path_history, Board& board) {
	// _zobrist_key is already maintained incrementally by make_move()
	path_history[board._zobrist_key]++;
}

// #7 / Plan B-1 - undoes a path-history push (record). The key is passed
// directly (no Board): exact mirror of record, a plain lookup, and the entry
// is erased at 0 to bound the map size.
void unrecord_position_in_history(PositionHistory& path_history, uint64_t key) {
	const auto it = path_history.find(key);
	if (it == path_history.end()) {
		return; // unbalanced call: should never happen
	}
	if (it->second <= 1) {
		path_history.erase(it);
	}
	else {
		it.value()--;
	}
}

// #11 repetition: keys of the current search path, root first (PathScope
// pushes/pops them, the root grogros_zero frame sets the base). Gives the
// search ply of a repeated position (see path_first_ply).
// Arena pruning (prune_full_arenas): nodes freed so far, retry gate per root
thread_local long long g_pruned_nodes = 0;
thread_local const Node* t_prune_root = nullptr;
thread_local long long t_prune_retry = 0;
bool prune_full_arenas(Node* root);

thread_local std::vector<uint64_t> g_path_keys;
thread_local int g_path_base = 0;
// XOR of the keys on the path: identifies the SET of path positions, which is
// all a repetition depends on (exact key of the cached path values)
thread_local uint64_t g_path_hash = 0;

// RAII: records the board position on construction, pops it on destruction.
// The Zobrist key is captured AT CONSTRUCTION (get_zobrist_key is not
// idempotent: it recomputes in O(64)) - the dtor never touches the Board, so
// push/pop pairing is structural. Balance guaranteed on EVERY exit path
// (early returns included) - see the plan's "Balance invariant".
struct PathScope {
	PositionHistory& _history;
	uint64_t _key;
	PathScope(PositionHistory& history, Board& board) : _history(history) {
		// _zobrist_key is already maintained incrementally by make_move()
		_key = board._zobrist_key;
		_history[_key]++;
		if (&_history == g_history_filter_owner) g_history_filter[_key % HISTORY_FILTER_SIZE]++;
		g_path_keys.push_back(_key);
		g_path_hash ^= _key;
	}
	~PathScope() {
		g_path_hash ^= _key;
		g_path_keys.pop_back();
		if (&_history == g_history_filter_owner) g_history_filter[_key % HISTORY_FILTER_SIZE]--;
		unrecord_position_in_history(_history, _key);
	}
	PathScope(const PathScope&) = delete;
	PathScope& operator=(const PathScope&) = delete;
};

// Stockfish-style twofold (defined below near other statics)
thread_local uint64_t g_search_root_key = 0;

bool position_is_draw_by_repetition(const PositionHistory& path_history, Board& board, uint8_t repetition_limit = search_repetition_limit) {
	const uint8_t count = position_history_count(path_history, board);
	// Twofold in search, root included: the 2nd occurrence scores draw
	// instantly, redirecting search to wins elsewhere. Game declaration
	// stays threefold (FIDE) in the game flow.
	if (count + 1 >= repetition_limit) return true;
	return false;
}

// Search ply (0 = root) of the first occurrence of key on the current path,
// -1 when it only occurs in the game history before the root
int path_first_ply(uint64_t key) {
	for (int i = g_path_base; i < (int)g_path_keys.size(); i++)
		if (g_path_keys[i] == key)
			return i - g_path_base;
	return -1;
}

// Evaluation of a draw (same fields as the draw branch of Board::evaluate)
const Evaluation& repetition_draw_eval() {
	static const Evaluation draw_eval = [] {
		Evaluation e;
		e._value = 0;
		e._evaluated = true;
		e._uncertainty = 0;
		e._winnable_white = 0;
		e._winnable_black = 0;
		e.get_WDL();
		e.get_average_score();
		return e;
	}();
	return draw_eval;
}

// Value of child c for the current path, nullptr = its stored value: the draw
// when it repeats a path position, its cached path value when the position
// was computed on this exact set of path positions.
inline const Evaluation* path_child_eval(const PositionHistory* path, Node* c) {
	if (path == nullptr)
		return nullptr;
	if (position_is_draw_by_repetition(*path, *c->_board))
		return &repetition_draw_eval();
	if (c->_has_path_value && c->_path_sig == (g_path_hash ^ c->_board->_zobrist_key))
		return &c->_path_value;
	return nullptr;
}

// Same for the value a shared node stores: only a position of the game played before
// the search is a draw, on every path (refresh_graph_values does the same)
inline const Evaluation* stored_child_eval(const PositionHistory* path, Node* c) {
	return path != nullptr && position_is_draw_by_repetition(*path, *c->_board) && path_first_ply(c->_board->_zobrist_key) < 0
		? &repetition_draw_eval() : nullptr;
}

void mark_position_as_draw(Board& board) {
	board._game_over_value = draw;
	board._game_over_checked = true;
}

void init_terminal_draw_child(Node* child, Board* board, Evaluator* eval, Network* network) {
	mark_position_as_draw(*board);

	child->_board = board;
	child->evaluate_position(eval, false, network, true);
	child->_fully_explored = true;
	child->_can_explore = false;
	child->_is_terminal = true;
}

// #11 Plan A - TT-seeded leaf carrying a trustworthy value taken from the TT.
// Structurally modelled on init_terminal_draw_child. Terminal detection comes
// first: Board::evaluate(check_game_over=true) does not COMPUTE game over
// (is_game_over() is commented out there, board.cpp:1548); it only READS
// _game_over_value. So compute it explicitly the way init_node does
// (get_moves then is_game_over) before evaluating. If the position really is
// terminal, Board::evaluate has already set the exact evaluation (mate/draw),
// than the TT scalar: keep it and set _is_terminal=true. Otherwise replace
// _deep_evaluation with the TT value (white-relative) and consistent derived
// fields (#1/#14). Counters identical to the draw leaf (_nodes=1,
// _iterations=1): the UCT exploration term (see pick_random_child, the
// exploration term over _iterations) then behaves exactly as it does for
// existing terminal/draw leaves.
// Bug #4 - the leaf is SEEDED, not frozen (_can_explore=true): a frozen leaf
// permanently poisons its ancestors with the first TT value ever probed
// (measured: Kb8 fortress reads +585 at 50k nodes instead of the converged 0,
// because early hot statics can never be refined). A seeded leaf refines like
// any node, so values converge exactly as with the TT off; the TT only saves
// the initial quiescence and seeds better priors. _fully_explored stays true
// (skips the initial quiescence in explore_new_move, keeps fec bookkeeping
// exact) and _initialized stays true (grogros_zero never reruns quiescence
// over the seed).
void init_tt_leaf_child(Node* child, Board* board, Evaluator* eval, Network* network, int white_relative_value) {
	child->_board = board;

	// Game over: Board::evaluate does not compute it (see above), so reproduce
	// the init_node sequence before evaluating.
	board->get_moves();
	board->is_game_over();

	child->evaluate_position(eval, false, network, true);

	if (board->_game_over_value != unterminated) {
		// Genuinely terminal: the exact evaluation (mate/draw) was already set by
		// Board::evaluate and beats the TT scalar - do not overwrite it.
		child->_is_terminal = true;
	}
	else {
		// _deep_evaluation == _static_evaluation here (evaluate_position copies it
		// when static_only=false); the explicit copy is kept on purpose: should that
		// default ever change, it is what guarantees a consistent base before
		// substituting the TT value and applying tt_fixup_derived (#1/#14).
		child->_deep_evaluation = child->_static_evaluation;
		child->_deep_evaluation._value = white_relative_value;
		child->_deep_evaluation._evaluated = true;
		tt_fixup_derived(child->_deep_evaluation, child->_deep_evaluation.uncertainty_byte());
	}

	child->_nodes = 1;
	child->_iterations = 1;
	child->_is_stand_pat_eval = false;
	child->_fully_explored = true;
	child->_can_explore = true;
	// Seeded, not frozen (bug #4): _initialized=true keeps grogros_zero from
	// rerunning quiescence over the TT seed on the first refinement visit.
	child->_initialized = true;
}

// Default constructor
Node::Node() {
	// Phase 6: pooled/stack storage leaves atomic_flag in an unclear state;
	// a set flag spins forever on first lock (shared-mode hang). Clear here
	// (covers stack roots), in NodeBuffer::init and get_first_free_node.
	_mtx.clear(std::memory_order_relaxed);
}

// Constructor taking a board
Node::Node(Board *board) {
	_mtx.clear(std::memory_order_relaxed);
	_board = board;
}

// Adds a child
void Node::add_child(Node* child, Move move) {
	// FIXME: check whether the move is already among the children?
	NodeLock lk(this);
	if (_children.contains(move)) {
		cout << "move already in children" << endl;
        return;
	}

	if (child == nullptr) {
		cout << "WHY DO WE ADD A NULL CHILD??" << endl;
		return;
	}

	if (move.is_null_move()) {
		cout << "null move added" << endl;
	}

	child->_parent_count++;
	ChildLink link;
	link._node = child;
	// Bug 2 model A (literal, decoupled per-edge): under DAG the edge counter
	// NEVER derives from the shared child->_nodes (which self-inflates in
	// cascade on a multi-parent node -> int overflow -> negative/billions/
	// random N). It starts at 0 and counts the iterations routed through
	// THIS edge. OFF: tree unchanged (= child->_nodes) -> byte-identical.
	link._propagated_nodes = g_tt_node_dag ? 0 : (int)child->_nodes;
	_children[move] = link;
	//_nodes += child->_nodes;
}

// Returns the number of children
size_t Node::children_count() const {
	return _children.size();
}

// Returns the first move that has not been added yet
Move Node::get_first_unexplored_move(bool fully_explored) {
	for (int i = 0; i < _board->_got_moves; i++) {
		Move move = _board->_moves[i];
		if (!_children.contains(move) || (fully_explored && _children[move]._node != nullptr && !_children[move]._node->_fully_explored)) {
			return move;
		}
	}

	return Move();
}

// Initialises the node from its board
void Node::init_node() {

	// Acquire load: in a shared tree, _initialized is only published once the node is ready
	if (std::atomic_ref<bool>(_initialized).load(std::memory_order_acquire)) {
		return;
	}

	// Phase 6 shared-tree: two threads can first-touch the same fresh node
	// concurrently (concurrent get_moves/sort_moves on the same _moves array
	// corrupts move gen). Double-checked lock; no-op on legacy path.
	// Callers (quiescence entry, grogros entry) hold no node lock here.
	NodeLock init_lk(this);
	if (_initialized) {
		return;
	}

	// The flag was set BEFORE the work: another thread saw the node initialized
	// during get_moves / sort_moves and during the trial move of assign_move_flags (board
	// modified in place), hence inconsistent boards in a shared tree. Published at scope exit
	// (before unlocking), on all return paths.
	struct InitPublish {
		bool& flag;
		~InitPublish() { std::atomic_ref<bool>(flag).store(true, std::memory_order_release); }
	} init_publish{ _initialized };

	if (_board == nullptr) {
		cout << "null board in init_node" << endl;
		return;
	}

	_board->get_moves();
	// Threefold (FIDE): only the search root carries the game history (buffer
	// boards drop it), and a position seen once before in the game is not a
	// finished game. The default twofold froze such a root as a draw with no
	// search at all; in-search repetitions are path-local (path_child_eval).
	_board->is_game_over(3);

	// If the game is over
	if (_board->_game_over_value != unterminated) {
		_fully_explored = true;
		_can_explore = false;
		_is_terminal = true;
		_proven = _board->_game_over_value == draw ? 2 : (_board->_game_over_value == white_win ? 1 : -1);

		// Stamp the exact terminal value into the deep evaluation: it may
		// still hold a static eval computed before terminality was known
		// (evaluate_position only READS _game_over_value). Without this, a
		// terminal mate stays invisible to selection and score: e.g. Qg7#
		// sat at 1 visit with deep=+1123 while a longer mate hogged the
		// tree, and the proven-win override in get_most_explored_child_move
		// (which keys off mate-scale deep values) could never fire.
		// Mirrors Board::evaluate's terminal branch (eval_core.cpp).
		if (_board->_game_over_value == draw) {
			_deep_evaluation._value = 0;
		}
		else {
			_deep_evaluation._value = -mate_value * _board->get_color();
		}
		_deep_evaluation._evaluated = true;
		_deep_evaluation._uncertainty = 0;
		_deep_evaluation._winnable_white = (_board->_game_over_value == white_win) ? 1.0f : 0.0f;
		_deep_evaluation._winnable_black = (_board->_game_over_value == black_win) ? 1.0f : 0.0f;
		_deep_evaluation.get_WDL();
		_deep_evaluation.get_average_score();

		return;
	}

	// Already sorted: the regenerated moves only need their flags
	if (_board->_sorted_moves) {
		_board->assign_all_move_flags();
		return;
	}

	// Sorting (which also flags the moves) waits for the first reader of the list: about half of
	// the quiescence nodes are cut before looking at a move. A shared tree sorts at once, the
	// flagging plays trial moves on the board and other threads read it once published.
	_moves_unsorted = true;
	if (g_shared_tree) {
		_moves_unsorted = false;
		_board->sort_moves();
	}
	else
		_board->reset_eval(); // side effect of the sort, read by pick_random_child (_adv)
}

// Sorts the moves init_node left unsorted. Same list as an immediate sort, and the state the
// evaluation cached on the board since then is kept.
void Node::sort_pending_moves() {
	if (!_moves_unsorted)
		return;
	NodeLock lk(this);
	if (!_moves_unsorted)
		return;
	const float adv = _board->_adv;
	const bool advancement = _board->_advancement;
	const bool displayed_components = _board->_displayed_components;
	_board->sort_moves();
	_board->_adv = adv;
	_board->_advancement = advancement;
	_board->_displayed_components = displayed_components;
	_moves_unsorted = false;
}

// #11 Plan B section 7 - anti-runaway guard. High constant (> any plausible
// real depth): fires ONLY on pathological non-repetition recursion
// (repetition is already cut by the Task 3 recheck).
// File-local (moteur mono-thread) ; defini avant grogros_zero (usage recursif).
thread_local int g_dag_recursion_depth = 0;
constexpr int DAG_MAX_RECURSION_DEPTH = 1024;

// #11 Plan B - diagnostic counters (toggle-gated, cumulative since the last
// GUI reset). They exist to SHOW WHAT HAPPENS (spin? sharing? deep
// recursion?) instead of guessing. Read by dag_debug_report.
thread_local long long g_dag_recheck_hits = 0;  // section 3: path-local repetitions cut
thread_local long long g_dag_link_hits = 0;     // link-on-create: shared node reused
thread_local long long g_dag_link_misses = 0;   // link-on-create: new node created
thread_local long long g_dag_variant_cuts = 0;  // get_exploration_variants: lines cut on a cycle
thread_local int g_dag_max_recursion_seen = 0;  // peak grogros_zero recursion depth

// Per-batch bounded detail (reset by dag_debug_report). The point is to SEE
// the first events (which move is shared, which cycle, which eval) without
// flooding the console or paying for to_fen() millions of times on the
// hottest path (perf #1). dag_dbg_take() returns true at most DAG_DBG_MAX
// times per batch; called only behind an already-true g_tt_node_dag guard.
thread_local int g_dag_dbg_emitted = 0;
constexpr int DAG_DBG_MAX = 40;

// TT probe scale (audit A1): the MCTS Plan-A probe must only consume MCTS-scale
// entries, never quiescence ply-depths. Implemented in zobrist.cpp.
void tt_set_probe_scale(int scale);

// COMPILE-TIME diagnostic switch. false -> dag_dbg_take() returns false at
// compile time, so every `if (dag_dbg_take()) cout...` block (and their
// to_fen() calls) AND dag_debug_report() become eliminated dead code: zero
// search overhead. Switch back to true to re-instrument (e.g. Bug 1 opt 1
// work). The g_dag_* counters stay (1 increment, negligible, never printed
// imprimes quand off).
constexpr bool dag_debug = false;

// Stockfish-style twofold: root position needs threefold (opponent might
// avoid repetition from game history), non-root positions draw at twofold
// (both sides in the search chose to return).

static bool dag_dbg_take() {
	if constexpr (!dag_debug) return false;
	if (g_dag_dbg_emitted >= DAG_DBG_MAX) return false;
	g_dag_dbg_emitted++;
	return true;
}

void dag_debug_report() {
	if constexpr (!dag_debug) return; // zero overhead when diagnostics are off
	cout << "[DAG] node_map=" << node_map.size()
	     << " link_hit=" << g_dag_link_hits
	     << " link_miss=" << g_dag_link_misses
	     << " recheck=" << g_dag_recheck_hits
	     << " variant_cut=" << g_dag_variant_cuts
	     << " max_rec=" << g_dag_max_recursion_seen
	     << " (detail=" << g_dag_dbg_emitted << "/" << DAG_DBG_MAX << ")" << endl;
	g_dag_dbg_emitted = 0; // fresh detail window on the next batch
}

// DAG mode: recomputes every DAG value reachable from root as the exact game
// value with draw on infinite play (graph_game.h). Single-threaded only (call site
// checks !g_shared_tree). Returns the number of reachable nodes.
thread_local long long g_dag_refresh_count = 0;
thread_local int g_dag_last_reach = 0;
thread_local bool g_dag_skip_final_refresh = false;
int refresh_graph_values(Node* root, const PositionHistory& game_history) {
	g_dag_refresh_count++;
	thread_local vector<Node*> nodes;
	thread_local GraphGame g;
	thread_local GraphGameScratch s;
	thread_local vector<int> value;
	nodes.clear(); g.clear();
	g.mate_from = mate_value / 10;
	g.mate_step = mate_ply;

	// Nodes are numbered on first discovery, the number is kept in the node (_graph_epoch says
	// for which refresh). One pass over the child maps: nodes[i] is graph node i.
	static std::atomic<unsigned> epoch_counter{ 0 };
	const unsigned epoch = ++epoch_counter;
	auto index_of = [&](Node* n) {
		if (n->_graph_epoch != epoch) {
			n->_graph_epoch = epoch;
			n->_graph_index = (int)nodes.size();
			nodes.push_back(n);
		}
		return n->_graph_index;
	};
	index_of(root);
	for (int i = 0; i < (int)nodes.size(); i++) {
		Node* n = nodes[i];
		// A repetition of a game-path position is a draw (root excluded: its key is in the history)
		const bool history_draw = n != root && position_history_count(game_history, *n->_board) > 0;
		// Never expanded by the search: its quiescence already gave its value, and the quiescence
		// nodes below it (most of the graph) are private to it and do not change
		const bool quiescence_leaf = n != root && n->_iterations <= 1;
		const bool leaf = n->_is_terminal || history_draw || quiescence_leaf;
		g.add_node(n->_board->_player, leaf, false, history_draw ? 0 : n->_deep_evaluation._value);
		if (quiescence_leaf) continue;
		int links = 0;
		for (auto const& [move, link] : n->_children) {
			if (link._node == nullptr) continue;
			links++;
			const int c = index_of(link._node);
			if (!leaf) g.add_child(c);
		}
		if (leaf) continue;
		if (links == 0) {
			g.terminal[i] = 1;
			continue;
		}
		// Stand pat: one more option when not every legal move has a child yet
		if (links < n->_board->_got_moves && n->_static_evaluation._evaluated) {
			g.has_floor[i] = 1;
			g.payoff[i] = n->_static_evaluation._value;
		}
	}
	const int reach = (int)nodes.size();
	g_dag_last_reach = reach;

	solve_graph_game(g, value, s);
	for (int i = 0; i < reach; i++) {
		Node* n = nodes[i];
		if (!g.terminal[i] && n->_deep_evaluation._value != value[i]) {
			Evaluation& e = n->_deep_evaluation;
			const bool was_certain = 10 * abs(e._value) > mate_value || (e._winnable_white == 0.0f && e._winnable_black == 0.0f);
			e._value = value[i];
			// A mate value is certain (same as tt_fixup_derived); other values keep their uncertainty
			if (10 * abs(e._value) > mate_value) {
				e._uncertainty = 0.0f;
				e._winnable_white = e._value > 0 ? 1.0f : 0.0f;
				e._winnable_black = e._value < 0 ? 1.0f : 0.0f;
			}
			// The value was a draw or a mate copied from a descendant, with its winning chances
			// (0/0, or one side only): they say nothing of the new value, and kept it at an average
			// score of 0.5. Back to those of the position itself.
			else if (was_certain && n->_static_evaluation._evaluated) {
				e._uncertainty = n->_static_evaluation._uncertainty;
				e._tt_uncertainty = n->_static_evaluation._tt_uncertainty;
				e._winnable_white = n->_static_evaluation._winnable_white;
				e._winnable_black = n->_static_evaluation._winnable_black;
			}
			n->_deep_evaluation.get_WDL();
			n->_deep_evaluation.get_average_score();
		}
		n->_has_path_value = false;
	}
	return reach;
}

// Nouveau GrogrosZero
struct SerializeGuard {
	std::unique_lock<std::recursive_mutex> lk;
	SerializeGuard(bool q = false) : lk(g_serialize_mutex, std::defer_lock) {
		static const bool on = (getenv("OPTI_SERIALIZE") != nullptr);
		static const bool on_q = (getenv("OPTI_SERIALIZE_Q") != nullptr);
		if ((q ? (on || on_q) : on)) lk.lock();
	}
};
void Node::grogros_zero(BoardBuffer* board_buffer, Evaluator* eval, const double alpha, const double beta, const double gamma, int iterations, int quiescence_depth, Network* network, PositionHistory *path_history, const clock_t max_time, BackupResult* out) {
	SerializeGuard _ser;
	// TODO:
	// Depth could be added
	// Keep the computation time

	// BUG: rn3rk1/pbppq1pp/1p2pb2/4N2Q/3PN3/3B4/PPP2PPP/R3K2R w KQ - 0 1
	// quiescence on it, then it hammers Rb1 after Qxh7... ??

	// FIXME: this should not happen
	if (iterations <= 0) {
		cout << "iterations <= 0 in grogros_zero" << endl;
		return;
	}

	// Recursion safety bound - ALWAYS ON (was DAG-only): refinement descents
	// recurse down existing tree edges, and a deep narrow line can exhaust the
	// main-thread stack (GUI crash: silent window death on the f6 analysis).
	// Repetition cuts normally fire long before this; the cap only catches
	// pathological non-repeating depth.
	constexpr int GROGROS_MAX_RECURSION_DEPTH = 96;
	if (g_dag_recursion_depth >= GROGROS_MAX_RECURSION_DEPTH) {
		return;
	}
	g_dag_recursion_depth += 1;
	if (g_dag_recursion_depth > g_dag_max_recursion_seen) {
		g_dag_max_recursion_seen = g_dag_recursion_depth;
	}
	struct DagRecGuard {
		~DagRecGuard() { g_dag_recursion_depth -= 1; }
	} _dag_rec_guard;
	if (g_dag_recursion_depth == 1)
		g_solver_root = this;

	// Computation time
	const clock_t begin_monte_time = clock();

	// #7 / B-1 - a single history owned at the root, threaded by pointer.
	// No more per-iteration clone: isolation between iterations is guaranteed
	// by the balanced push/pop (PathScope) in explore_new_move /
	// explore_random_child - every iteration restores the history to this state.
	PositionHistory local_path_history;
	PositionHistory* base_path_history = path_history != nullptr ? path_history : &local_path_history;
	// Seed with the game prefix: the root node shares the live board, so
	// its _positions_history IS the game history; buffer boards carry none
	// (copy drops it), keeping today's behavior there. Without this,
	// repetitions spanning game + search are invisible in the tree.
	if (path_history == nullptr) {
		local_path_history = _board->_positions_history;
		// Seen once in the game: not a draw yet, only its third occurrence is
		if (g_game_threefold)
			for (auto it = local_path_history.begin(); it != local_path_history.end();)
				it = it->second < 2 ? local_path_history.erase(it) : std::next(it);
	}
	ensure_position_in_history(*base_path_history, *_board);
	// Twofold in search, root included: a repeat (even of the root position)
	// scores draw instantly, freeing NPS from drawish lines and redirecting
	// it to wins elsewhere. Game declaration stays threefold (FIDE).
	if (g_dag_recursion_depth == 0)
		g_search_root_key = _board->_zobrist_key;

	// Search root: the path stack starts here (ply 0), restored on exit
	struct RootPathGuard {
		size_t size; int base; uint64_t hash; int fortress; bool on;
		~RootPathGuard() { if (on) { g_history_filter_owner = nullptr; g_path_keys.resize(size); g_path_base = base; g_path_hash = hash; g_fortress_half_moves = fortress; } }
	} _root_path{ g_path_keys.size(), g_path_base, g_path_hash, g_fortress_half_moves, path_history == nullptr };
	if (path_history == nullptr) {
		g_fortress_half_moves = _board->_half_moves_count;
		g_path_base = (int)g_path_keys.size();
		g_path_keys.push_back(_board->_zobrist_key);
		g_path_hash = _board->_zobrist_key;
		history_filter_start(*base_path_history);
	}

	// INITIALISATION
	if (!_initialized) {
		const uint32_t q_path_draws_before = g_q_path_draws;
		quiescence(board_buffer, eval, quiescence_depth, alpha, beta, -INT32_MAX, INT32_MAX, network, true, 0, base_path_history);
		if (g_q_path_draws != q_path_draws_before) _q_path_tainted = true; // see explore_new_move
		_iterations++;
	}

	// Value for the path when nothing below updates it (early returns)
	if (out != nullptr) {
		out->value = _deep_evaluation;
		out->set = true;
	}

	// Nothing to do if the game is over
	if (_is_terminal) {
		_iterations++;
		_time_spent += clock() - begin_monte_time;

		return;
	}

	// #11 Plan A - frozen TT leaf: never re-evaluated, never expanded.
	// OFF-safe: every pre-existing _can_explore=false is also _is_terminal
	// (already caught above); only fires for the TT leaf (ON).
	if (!_can_explore) {
		_iterations++;
		_time_spent += clock() - begin_monte_time;

		return;
	}

	// FIXME: this should not happen
	if (_board->_got_moves <= 0) {
		cout << "no moves in grogros_zero" << endl;
		return;
	}

	// Exploration
	if (g_shared_trace) t_dbg_descents = 0;
	// DAG mode: exact refresh every exact_next iterations (outermost frame only)
	int exact_since = 0, exact_next = dag_refresh_period(0);
	while (iterations > 0) {
		if (g_shared_trace) t_dbg_descents++;

		// Wall-clock budget: stop cleanly when the deadline is reached
		// (max_time == 0 keeps the pure iteration-count behaviour).
		// Hard deadline (TIME mode): abort flag set by quiescence sampling.
		if (g_shared_trace && t_dbg_descents < 3) { fprintf(stderr, "[LOOP] iters=%d maxtime=%d abort=%d\n", iterations, (int)max_time, (int)g_search_abort.load()); fflush(stderr); }
		if (max_time != 0 && clock() - begin_monte_time >= max_time)
			break;
		if (g_search_abort)
			break;

		// Search root, arenas full: collapse light subtrees so expansion goes on
		// (retried only after 1000 more iterations when nothing could be freed)
		if (path_history == nullptr && (monte_board_buffer.is_full() || monte_node_buffer.is_full())
			&& (t_prune_root != this || _iterations >= t_prune_retry)) {
			t_prune_root = this;
			if (!prune_full_arenas(this))
				t_prune_retry = _iterations + 1000;
		}

		// When the buffers are full we stop expanding and refine the existing tree.
		const bool can_expand = !monte_board_buffer.is_full() && !monte_node_buffer.is_full();

		// EXPLORING A NEW MOVE
#ifdef _WIN32
		const int fec = probe_fully_explored_count(this);
		if (fec < 0) {
			std::cerr << "[FEC-probe] SEH walking _children of node " << (void*)this
				<< " slot=" << (monte_node_buffer._init && monte_node_buffer._nodes != nullptr ? (long long)(this - monte_node_buffer._nodes) : -999999LL)
				<< " size=" << children_count() << " got_moves=" << (int)_board->_got_moves
				<< " fen=" << (_board != nullptr ? _board->to_fen() : string("<null>")) << std::endl;
			const unsigned char* p = reinterpret_cast<const unsigned char*>(this);
			std::cerr << std::hex;
			for (size_t off = 0; off < sizeof(Node); off += 16) {
				std::cerr << "  +" << off << ":";
				for (size_t k = 0; k < 16 && off + k < sizeof(Node); k++)
					std::cerr << " " << (int)p[off + k];
				std::cerr << "\n";
			}
			std::cerr << std::dec;
			cout << "FEC probe failed - stopping search gracefully" << endl;
			break;
		}
		if (can_expand && fec < _board->_got_moves) {
#else
		if (can_expand && get_fully_explored_children_count() < _board->_got_moves) {
#endif
			explore_new_move(board_buffer, eval, alpha, beta, gamma, quiescence_depth, network, base_path_history, out);
		}

		// EXPLORING AN ALREADY-EXPLORED MOVE (refinement)
		else if (children_count() > 0) {

			// Forced round-robin: every Nth descent THROUGH THIS NODE goes to
			// the LEAST-visited child. Uses the persistent _iterations counter,
			// NOT a per-call loop index (the GUI worker calls grogros_zero(1)
			// per tick: a local index would stay 0 forever and the guard would
			// never fire - which is exactly what happened before this fix).
			// Early WDL verdicts are unreliable (a sacrifice only proves itself
			// several quiet plies deeper), so the scheduler must not be allowed
			// to starve a line to death before its subtree had any chance to
			// speak. Env-tunable (OPTI_FORCED_EVERY), strictly OFF by default
			// (the < (1<<30) early-out keeps default behaviour bit-identical).
			Move forced;
			if (g_forced_every > 0 && g_forced_every < (1 << 30) && (int)_iterations % g_forced_every == g_forced_every - 1) {
				long long min_visits = LLONG_MAX;
				for (auto const& [move, link] : _children) {
					if (link._node && !link._node->_is_terminal && link._chosen_iterations < min_visits) {
						min_visits = link._chosen_iterations;
						forced = move;
					}
				}
				if (!forced.is_null_move())
					g_forced_fired.fetch_add(1, std::memory_order_relaxed);
			}

			// No per-frame exclusion any more: a repetition child is scored as a
			// draw for this path (selection + backup) instead of being cut
			explore_random_child(board_buffer, eval, alpha, beta, gamma, quiescence_depth, network, base_path_history, nullptr, forced, out);
		}

		// Buffers full AND nothing to refine here: clean stop + single log line
		else {
			if (!g_buffers_full_logged) {
				// (_nodes of this node was printed here: "capped at 1 nodes" at a leaf)
				cout << "buffer full - " << monte_node_buffer._length - (int)monte_node_buffer._free_indices.size()
				     << " nodes in use, refining the existing tree" << endl;
				g_buffers_full_logged = true;
			}
			break;
		}

		iterations--;
		if (g_tt_node_dag && !g_shared_tree && g_dag_recursion_depth == 1 && ++exact_since >= exact_next) {
			const int reach = refresh_graph_values(this, *base_path_history);
			exact_since = 0;
			exact_next = dag_refresh_period(reach);
		}
	}

	// FIXME: this should not happen. Under DAG, _nodes is a per-edge proxy
	// bound (Bug 2 model A, clamped >=0): tree guard silenced (Task 4).
	if (!g_tt_node_dag && _nodes <= 0) {
		cout << "negative nodes in grogros zero???" << endl;
	}
	// Final exact refresh of the DAG at the end of the outermost call
	if (g_tt_node_dag && !g_shared_tree && g_dag_recursion_depth == 1 && !g_dag_skip_final_refresh)
		refresh_graph_values(this, *base_path_history);

	// Computation time
	_time_spent += clock() - begin_monte_time;

	return;
}

// TD-001: node_map (DAG-only index) must not grow unbounded. Mirror the TT
// amortized policy (zobrist.cpp Audit A2): when size reaches the node-pool
// capacity, evict ~1/8 of the entries with a deterministic stride. Erasing a
// map entry never touches the Node itself: a later probe just misses and
// rebuilds (tree-equivalent), so eviction is always safe. Callers hold the
// same locking as the insert they precede (mlock in shared publish paths).
inline void enforce_node_map_cap() {
	if (!g_tt_node_dag) return;
	const int cap = monte_node_buffer._length > 0 ? monte_node_buffer._length : (1 << 20);
	if (static_cast<int>(node_map.size()) < cap) return;
	size_t target = node_map.size() / 8 + 1;
	size_t idx = 0;
	for (auto it = node_map.begin(); it != node_map.end() && target > 0;) {
		if ((idx++ % 8) == 0) { it = node_map.erase(it); --target; }
		else ++it;
	}
}

// Explores a new move
void Node::explore_new_move(BoardBuffer* board_buffer, Evaluator* eval, double alpha, double beta, double /*gamma*/, int quiescence_depth, Network* network, PositionHistory *path_history, BackupResult* out) {

	// Take the first unexplored move.
	// Phase 6: in shared mode the unlocked pre-scan is skipped entirely
	// (concurrent insert/rehash makes even contains() unsafe); the claim
	// section below re-scans under lock.
	Move move;
	sort_pending_moves();
	if (!g_shared_tree) {
		move = get_first_unexplored_move(true);

	// GUARD: a null return means the expansion bookkeeping disagreed with the
	// unexplored-move scan. Without this, the null move used to be "played"
	// (a self-capture on a1) and added as a phantom child whose garbage
	// evaluation NaN-poisoned every subsequent score.
	if (move.is_null_move()) {
		if (getenv("ENM_DEBUG") != nullptr) {
			std::cerr << "[ENM-null] children=" << children_count() << " got_moves=" << (int)_board->_got_moves << std::endl;
			for (int i = 25; i < (int)_board->_got_moves && i < max_moves; i++) {
				const Move& mv = _board->_moves[i];
				std::cerr << "   [" << i << "] (" << (int)mv.start_row << "," << (int)mv.start_col
					<< ")->(" << (int)mv.end_row << "," << (int)mv.end_col
					<< ") promo=" << (int)mv.get_promo_piece()
					<< " contained=" << (_children.contains(mv) ? 1 : 0) << std::endl;
			}
		}
		return;
	} // end shared-skip pre-scan
	}

	// Phase 6 shared-tree claim: re-scan under the node lock (the unlocked
	// pre-scan above may be stale) and publish a placeholder edge so no two
	// threads build the same move. Legacy path: no-op (move stands).
	bool claimed_mine = false;
	if (g_shared_tree) {
		NodeLock lk(this);
		Move fresh = get_first_unexplored_move(true);
		if (fresh.is_null_move()) return; // everything claimed/published for now
		move = fresh;
		// TEMPORARY shared-protocol bisection (remove after): no placeholder
		// insert (pure re-scan). Tests whether placeholder lifecycle corrupts.
		static const bool no_placeholder = (getenv("OPTI_NOPLACEHOLDER") != nullptr);
		if (!no_placeholder) {
			auto it = _children.find(move);
			if (it == _children.end()) {
				_children[move] = ChildLink(); // placeholder: _node == nullptr until publish
				claimed_mine = true;
				g_dbg_claims.fetch_add(1, std::memory_order_relaxed); // TEMPORARY
			}
			else if (it->second._node == nullptr) {
				return; // another thread's claim in flight; retry/refine next iteration
			}
		}
		// else: present real node (re-explore case) — adopt, not ours.
	}

	// Release our placeholder claim without publishing (early exits below).
	// No-op on legacy path and when nothing was claimed.
	auto drop_claim = [&]() {
		if (g_shared_tree && claimed_mine) {
			NodeLock lk(this);
			auto it = _children.find(move);
			if (it != _children.end() && it->second._node == nullptr) { _children.erase(it); g_dbg_claims.fetch_add(1000000, std::memory_order_relaxed); }
		}
	};

	// Every exit drops an unpublished claim, including those without an explicit
	// drop_claim() (a placeholder left behind blocks the move for every thread).
	struct ClaimGuard {
		decltype(drop_claim)& drop;
		~ClaimGuard() { drop(); }
	} claim_guard{ drop_claim };

	// #7 / B-1 - single threaded history (no more per-move copy).
	PositionHistory& branch_history = *path_history;

	// Child node
	Node *child = nullptr;

	// #11 Plan A - true only in the "new node, not a draw" case: the only
	// case where the TT leaf may short-circuit quiescence.
	bool created_new_node = false;

	// If this move was already explored, but not completely
	// Phase 6: a claimed placeholder counts as FRESH (we own it); a present
	// real node is adopted (re-explore). Legacy: contains check unchanged.
	// Shared: single locked find (the unlocked contains/operator[] below used
	// to race concurrent inserts/rehash -> map corruption -> two edges linked
	// to the same node, e.g. hxg3/Rxe7 sharing one node+board).
	bool already_explored = false;
	ChildLink* child_link = nullptr;
	if (g_shared_tree) {
		NodeLock lk(this);
		auto it = _children.find(move);
		if (it != _children.end() && it->second._node == nullptr && !claimed_mine)
			return; // another thread's claim in flight; retry next iteration
		already_explored = (it != _children.end() && it->second._node != nullptr);
	}
	else {
		already_explored = _children.contains(move);
		child_link = already_explored ? &_children[move] : nullptr;
	}
	if (g_shared_tree && claimed_mine) {
		already_explored = false;
		child_link = nullptr;
	}

	if (already_explored) {
		// Phase 6: SINGLE lock span (non-recursive spinlock: never nest!).
		NodeLock alock(this);
		int snap_prop = 0;
		if (g_shared_tree) {
			auto it = _children.find(move);
			child = (it != _children.end()) ? it->second._node : nullptr;
			if (child == nullptr) return;
			snap_prop = (it->second._node != nullptr) ? it->second._propagated_nodes : 0;
		}
		else {
			child = child_link->_node;
			snap_prop = child_link ? child_link->_propagated_nodes : 0;
		}
		if (!g_tt_node_dag && _nodes <= snap_prop) {
			cout << "child nodes >= nodes???" << endl;
		}
		if (!g_tt_node_dag) {
			_nodes -= snap_prop;
		}
	}
	else {
		// Take a slot in the buffer
		Board* new_board = board_buffer->get_first_free_board();

		if (new_board == nullptr) {
			drop_claim();
			return;
		}

		new_board->copy_data(*_board, false, false);
		new_board->_is_active = true;
		new_board->make_move(move, false, true);

		// If the position already appears in the path history, treat it as a draw.
		// This is specific to the current path; it must not live in the parent nodes.
		// Tree mode: a terminal draw leaf (the node only has this path). DAG: the
		// parent may be shared, so the child is a normal unshared node and the
		// draw is applied per path by backup_value / pick_random_child.
		const bool repeats = position_is_draw_by_repetition(branch_history, *new_board);
		if (repeats && !g_tt_node_dag) {
			// Test position: 3Q2k1/5p1p/2p1p3/2p1P1pq/5P2/4K3/6PP/2r5 b - - 1 4
			// Test position with known bugs: 6kr/4K2p/7B/3bN3/8/8/8/8 b - - 19 10

		// Create the child node
		child = monte_node_buffer.get_first_free_node();

		if (child == nullptr) {
			// Saturation plug (bug #1): the board popped above was never
			// attached — give the slot back, or boards drain while nodes
			// are full and both arenas end up wedged.
			if (new_board->_buffer_index >= 0 && !monte_board_buffer._bulk_resetting) {
				monte_board_buffer.free_index(new_board->_buffer_index);
			}
			drop_claim();
			return;
		}

			init_terminal_draw_child(child, new_board, eval, network);
			child->_nodes = 1;
			child->_iterations = 1;
		}

		// Otherwise create a new node normally
		else {
			// zobrist key is already computed incrementally by make_move()

			// #11 Plan B - link-on-create. If a position with the same Zobrist key is
			// already a LIVE Node, link the edge to that shared Node instead of
			// rebuilding a subtree. The draw branch (above) always produces a distinct
			// leaf - never shared. OFF: skips everything.
		Node* shared = nullptr;
		if (g_tt_node_dag && !repeats) {
			// Phase 6: node_map is per-thread; guard for shared-tree future.
			std::unique_lock<std::mutex> mlock(g_node_map_mutex, std::defer_lock);
			if (g_shared_tree) mlock.lock();
			const auto it = node_map.find(dag_key(*new_board));
			if (it != node_map.end()) {
				shared = it->second;
				// Liveness: the entry may point at a recycled node (GUI
				// play_move_keep recycles while another arena's map still
				// references it; recycled nodes are _is_active=false).
				// Stale => miss (rebuild below). A recycled slot can also be live
				// again for another position (recycle_detached_node erases by the
				// raw Zobrist key, the map uses dag_key): check the position too.
				if (shared != nullptr && (!shared->_is_active || shared->_board == nullptr
					|| dag_key(*shared->_board) != dag_key(*new_board)))
					shared = nullptr;
			}
		}

		if (shared != nullptr) {
				// Hit: no allocation. Give the buffer board back and point at the
				// existing Node; add_child (below) links the edge and increments
				// shared->_parent_count. created_new_node stays false -> no Plan A
				// TT probe on a shared node.
				if (new_board->_buffer_index >= 0 && !monte_board_buffer._bulk_resetting) {
					monte_board_buffer.free_index(new_board->_buffer_index);
				}
				child = shared;
				g_dag_link_hits++;
				// Bounded detail: WHICH position is reused, by how many parents
				// (before the add_child increment). Confirms sharing actually happens.
				if (dag_dbg_take()) {
					cout << "[DAG] link-hit key=" << std::hex << shared->_board->_zobrist_key
					     << std::dec << " pc=" << shared->_parent_count
					     << " nodes=" << shared->_nodes
					     << " @ " << shared->_board->to_fen() << endl;
				}
			}
			else {
			// Miss: normal creation + registration in node_map.
			child = monte_node_buffer.get_first_free_node();

			if (child == nullptr) {
				// Saturation plug (bug #1): same orphaned-board give-back as above.
				if (new_board->_buffer_index >= 0 && !monte_board_buffer._bulk_resetting) {
					monte_board_buffer.free_index(new_board->_buffer_index);
				}
				drop_claim();
				return;
			}

			child->_board = new_board;
			created_new_node = true;

			// Phase 6: in shared mode the node_map insert moves to publish
			// (only COMPLETE nodes publish; a mid-build registration would
			// hand another thread a half-built node). Legacy: unchanged.
			if (g_tt_node_dag && !g_shared_tree && !repeats) {
				enforce_node_map_cap();
				node_map[dag_key(*new_board)] = child;
				g_dag_link_misses++;
			}
			}
		}
	}

    if (child == nullptr) {
        cout << "null child and shouldn't be (explore_new_move)" << endl;
        drop_claim();
        return;
    }

	// #11 Plan A - TT probe (toggle OFF by default). Only on a freshly created
	// non-draw node: repetition draws are path-dependent (already short-
	// circuited above) and must never be read as a position value. Bounds
	// (STANDPAT/BETA/ALPHA) are never reused as a node value (bound semantics
	// without a window make no sense in MCTS). _depth is required to be in the
	// write-back band: a genuine refined subtree, not a quiescence leaf. Note:
	// child->_board is read (not new_board, out of scope here since it is
	// declared in the else branch); created_new_node guarantees child->_board
	// == the freshly created new_board, with its Zobrist key already computed.
	if (g_tt_main_search && created_new_node) {
		tt_set_probe_scale(1); // audit A1: consume MCTS-scale entries only
		const ZobristEntry* tt_entry = transposition_table.probe(child->_board->_zobrist_key);
		tt_set_probe_scale(0);
		if (tt_entry != nullptr
			&& tt_entry->_flag == TT_EXACT
			&& tt_entry->_depth >= QDEPTH_BAND + MIN_REUSE_LOG2) {
			const int tt_eval = tt_entry->_eval;
			init_tt_leaf_child(child, child->_board, eval, network, tt_eval * child->_board->get_color());
			child->_deep_evaluation._tt_uncertainty = tt_entry->_uncertainty;
		}
	}

	if (!child->_fully_explored) {

		PathScope _ps(branch_history, *child->_board);

		int child_depth = quiescence_depth;

		if (!_board->_player_in_check) {

		// Selective deepening by static-eval quality rank (Phase 1.1): the
		// child is static-evaled (cheap, no quiescence) and ranked against
		// explored siblings from the mover's perspective. Rank 0 -> full
		// depth, ranks 1-4 -> mid, rest -> tail.
		if (g_selective_deepening || g_adaptive_quiescence) {
			if (!child->_static_evaluation._evaluated) {
				child->evaluate_position(eval, false, network, true);
			}
			const int child_v = _board->_player
				? child->_static_evaluation._value
				: -child->_static_evaluation._value;
			int explored = 0;
			// Phase 6: siblings map walked while other threads publish;
			// unlocked iteration races rehash (skipped/ghost entries).
			NodeLock rlock(this);
			for (auto const& [mv, cl] : _children) {
				if (cl._node != nullptr && cl._node != child
					&& cl._node->_fully_explored
					&& cl._node->_static_evaluation._evaluated) {
					const int sib_v = _board->_player
						? cl._node->_static_evaluation._value
						: -cl._node->_static_evaluation._value;
					if (sib_v > child_v) explored++;
				}
			}

			if      (explored >= 5) child_depth = g_selective_tail_depth;
			else if (explored >= 1) child_depth = min(quiescence_depth, g_selective_mid_depth); // configurable 10,6,2 etc
		}

			// Adaptive quiescence: further reduce by static eval on top of selective.
			if (g_adaptive_quiescence && child_depth > 0) {
				if (!child->_static_evaluation._evaluated) {
					child->evaluate_position(eval, false, network, true);
				}

				const uint8_t mover = _board->_array[move.start_row][move.start_col];
				const uint8_t capt = _board->_array[move.end_row][move.end_col];
				const bool is_capture = capt != none && mover != none;

				static constexpr int piece_vals_see[13] = { 0, 100, 320, 330, 500, 900, 10000, 100, 320, 330, 500, 900, 10000 };
				const int eval_delta = _board->_player ? (child->_static_evaluation._value - _static_evaluation._value) : (_static_evaluation._value - child->_static_evaluation._value);

				if (is_capture) {
					if (piece_vals_see[capt] < piece_vals_see[mover]) {
						if      (eval_delta < -500)  child_depth = 0;
						else if (eval_delta < -100)  child_depth = min(child_depth, 4);
					}
				}
				else {
					if      (eval_delta < -500)  child_depth = 0;
					else if (eval_delta < 0)     child_depth = min(child_depth, 4);
				}
			}
		}

		// Save the existing deep evaluation before quiescence potentially
		// overwrites it with a shallower result (selective deepening).
		// If the child already had a deeper searched evaluation (from a
		// previous quiescence or DAG sharing), preserve it entirely.
		const Evaluation old_deep_evaluation = deep_snapshot(child);
		const int old_quiescence_depth = child->_quiescence_depth;

		const uint32_t q_path_draws_before = g_q_path_draws;
		child->quiescence(board_buffer, eval, child_depth, alpha, beta, -INT32_MAX, INT32_MAX, network, true, 0, &branch_history);
		// Deadline abort inside the leaf quiescence: its value is a partial bound, not
		// the child's value. Undo the expansion instead of publishing it: a fresh child
		// (and the quiescence nodes built under it) is freed, an existing one gets its
		// previous value back and stays unexplored. No backup on this path.
		if (g_search_abort) {
			if (created_new_node) {
				child->reset(true); // also drops its node_map entry (recycle_detached_node)
				recycle_detached_node(child);
			}
			else {
				child->_deep_evaluation = old_deep_evaluation;
				child->_quiescence_depth = old_quiescence_depth;
			}
			return;
		}
		// The leaf value holds a repetition draw of THIS path: unpublish the node, a
		// transposition reached without that history must build its own (no GHI).
		if (g_q_path_draws != q_path_draws_before) {
			child->_q_path_tainted = true;
			if (g_tt_node_dag && !g_shared_tree) {
				const auto it = node_map.find(dag_key(*child->_board));
				if (it != node_map.end() && it->second == child) node_map.erase(it);
			}
		}

		// If the child had a deeper quiescence result before, restore it.
		// This prevents selective deepening (depth 0) from overwriting a correct
		// deep evaluation with a stale stand-pat value.
		// Compare by quiescence_depth (not by "which is better for side-to-move",
		// which breaks mate scores: e.g. -M3 is more accurate than +50 even
		// though +50 looks "better" for the side-to-move).
		if (old_deep_evaluation._evaluated && child->_deep_evaluation._evaluated
			&& old_quiescence_depth > child_depth) {
			child->_deep_evaluation = old_deep_evaluation;
			child->_quiescence_depth = old_quiescence_depth;
		}

		child->_fully_explored = true;
}










	// rnb1kbnr/ppp1pppp/2q5/1B6/8/2N5/PPPP1PPP/R1BQK1NR b KQkq - 3 4
	// rnb1kbnr/ppp1pppp/2q5/8/8/2N5/PPPP1PPP/R1BQKBNR w KQkq - 2 4: here Bb5 -> +114 instead of +895

	// Increase the node count. Bug 2 model A: under DAG do NOT absorb
	// child->_nodes (which may be a SHARED subtree created by another parent
	// -> desync then negative underflow). The per-edge accumulation clamped
	// >=0 is done below (reseed propagated). OFF: tree line unchanged ->
	// inchangee -> byte-identique.
	if (!g_tt_node_dag) {
		_nodes += child->_nodes;
	}

	if (!g_tt_node_dag && _nodes <= 0) {
		cout << "negative nodes in explore_new_move???" << endl;
	}

	if (!g_tt_node_dag && child->_nodes <= 0) {
		cout << "negative nodes in explore_new_move child???" << endl;
	}

	// Phase 6: atomic init (shared-tree concurrent first-touch).
	{
		int zero = 0;
		child->_iterations.compare_exchange_strong(zero, 1, std::memory_order_relaxed);
	}

	// Add the child
	if (!already_explored) {
		if (g_shared_tree && claimed_mine) {
			NodeLock lk(this);
			if (_children[move]._node == nullptr) {
				_children[move]._node = child;
				_children[move]._propagated_nodes = g_tt_node_dag ? 0 : (int)child->_nodes;
				child->_parent_count++;
				if (_children[move]._chosen_iterations == 0) _children[move]._chosen_iterations = 1;
				// Same publication rule as the single-thread path: never a path-local node
				// (repetition of this path, or a leaf whose quiescence met a path draw)
				if (g_tt_node_dag && !child->_q_path_tainted && !position_is_draw_by_repetition(branch_history, *child->_board)) {
					std::lock_guard<std::mutex> mlock(g_node_map_mutex);
					enforce_node_map_cap();
					node_map[dag_key(*child->_board)] = child;
					g_dag_link_misses++;
				}
			}
			else if (_children[move]._node != nullptr) {
				child = _children[move]._node;
			}
			child_link = nullptr;
		}
		else if (g_shared_tree) {
			// Shared NOPLACEHOLDER bisection path (no claim): locked
			// insert-or-adopt, never the unlocked legacy add_child below.
			NodeLock lk(this);
			auto it = _children.find(move);
			if (it == _children.end() || it->second._node == nullptr) {
				_children[move]._node = child;
				_children[move]._propagated_nodes = g_tt_node_dag ? 0 : (int)child->_nodes;
				child->_parent_count++;
				if (_children[move]._chosen_iterations == 0) _children[move]._chosen_iterations = 1;
				// Same publication rule as the single-thread path: never a path-local node
				// (repetition of this path, or a leaf whose quiescence met a path draw)
				if (g_tt_node_dag && !child->_q_path_tainted && !position_is_draw_by_repetition(branch_history, *child->_board)) {
					std::lock_guard<std::mutex> mlock(g_node_map_mutex);
					enforce_node_map_cap();
					node_map[dag_key(*child->_board)] = child;
					g_dag_link_misses++;
				}
			}
			else {
				child = it->second._node;
			}
			child_link = nullptr;
		}
		else {
			add_child(child, move);
			child_link = _children.contains(move) ? &_children[move] : nullptr;
		}
	}

	// Phase 6 shared-mode edge writes via re-locked find-by-move
	// (no dangling ChildLink refs across unlocks). Legacy untouched.
	if (g_shared_tree) {
		NodeLock lk(this);
		if (_children.contains(move) && _children[move]._node != nullptr) {
			if (_children[move]._chosen_iterations == 0) _children[move]._chosen_iterations = 1;
			if (g_tt_node_dag) _children[move]._propagated_nodes += 1;
			else _children[move]._propagated_nodes = child->_nodes;
		}
	}
	else {
		if (child_link->_chosen_iterations == 0) {
			child_link->_chosen_iterations = 1;
		}
		if (g_tt_node_dag) {
			_nodes += 1;
			child_link->_propagated_nodes += 1;
		}
		else {
			child_link->_propagated_nodes = child->_nodes;
		}
	}
	if (g_tt_node_dag && !g_shared_tree) {
		_nodes += 1;
	}
	else if (g_tt_node_dag && g_shared_tree) {
		_nodes += 1;
	}
	// DAG: this descent is one visit. A linked shared child keeps the visits made through
	// its other parents; importing them made this node look explored and starved it.
	_iterations += g_tt_node_dag ? 1 : (int)child->_iterations;

	// Have all moves already been explored?
	bool all_moves_explored = (get_fully_explored_children_count()) == _board->_got_moves;

	// TEST: R3r1k1/1P3p2/3p2p1/5n2/4rb2/2P1p2P/4N3/2BK4 b - - 1 35
	//2R1r1k1/1P3p2/3p2p1/5nb1/4r3/2P1p2P/4N3/2BK4 b - - 3 36

	// TESTS: Q7/4p2p/3k4/5p2/4q3/6P1/P2PPK2/8 w - - 2 39

	// All moves explored, so update the board evaluation with the best move -
	// selected by SEARCHED VALUE (negamax hygiene; see quiescence post-loop and
	// explore_random_child): get_node_score ranking decoupled from value exactly
	// in tactical positions, propagating sibling evaluations over the best line.
	// Stand pat (null move) while some moves are still unexplored
	const bool standpat = g_standpat_mode == 0 ? !all_moves_explored
		: g_standpat_mode == 1 && children_count() < (size_t)_board->_got_moves;
	const Move best_move = backup_value(alpha, beta, standpat, g_tt_node_dag ? &branch_history : nullptr, Move(), nullptr, out);
	_is_stand_pat_eval = best_move.is_null_move();

	// FIXME: what to do when every child has been examined and no move improves the evaluation?
	// - Option 1: keep the evaluation with no move attached
	// - Option 2: keep the evaluation of the best move
	// Probably harmless: one ply deeper, explore_random_child() picks the best move anyway
}

// Explores a pseudo-random child board
// Virtual loss (Lazy SMP): an edge being refined counts as penalized visits
// so sibling threads spread out instead of herding the same stale-value line.
// RAII: armed after the edge resolves, released on every exit below.
struct InflightGuard {
	Node* p; Move m; bool armed;
	InflightGuard(Node* p_, const Move& m_) : p(p_), m(m_), armed(false) {
		NodeLock lk(p);
		auto it = p->_children.find(m);
		if (it != p->_children.end() && it->second._node != nullptr) {
			// NOTE: mutate via operator[] (existing idiom): this tsl
			// find-iterator yields a const second (writes through it do
			// not compile). Same lock span: find-then-[] is atomic.
			p->_children[m]._inflight.fetch_add(1, std::memory_order_relaxed);
			armed = true;
		}
	}
	~InflightGuard() {
		if (!armed) return;
		NodeLock lk(p);
		auto it = p->_children.find(m);
		if (it != p->_children.end()) p->_children[m]._inflight.fetch_sub(1, std::memory_order_relaxed);
	}
};
void Node::explore_random_child(BoardBuffer* board_buffer, Evaluator* eval, double alpha, double beta, double gamma, int quiescence_depth, Network* network, PositionHistory *path_history, DagExcl* dag_excl, Move forced, BackupResult* out) {

	// Pick a random child - or descend into the FORCED one (round-robin guard
	// against verdict-starvation of under-proven lines; see grogros_zero)
	Move move;
	if (!forced.is_null_move() && _children.contains(forced)) {
		move = forced;
	}
	else {
		move = pick_random_child(alpha, beta, gamma, dag_excl, g_tt_node_dag ? path_history : nullptr);
	}

	// Nothing acyclic/explorable left to refine here. Count the iteration
	// and return WITHOUT touching _children[move]: with DAG off this used to
	// fall through to operator[], which silently INSERTED a phantom child
	// keyed by Move() whose null _node crashed the descent one frame later.
	if (move.is_null_move()) {
		_iterations++;
		return;
	}

	// Phase 6 shared tree: snapshot the edge under lock, never hold a
	// ChildLink reference across the recursion below (rehash safety).
	// Legacy: direct reference (no concurrent mutation), unchanged.
	ChildLink* child_link = nullptr;
	Node *child = nullptr;
	int snap_propagated = 0;
	if (g_shared_tree) {
		NodeLock lk(this);
		auto it = _children.find(move);
		if (it == _children.end() || it->second._node == nullptr) { _iterations++; return; }
		child = it->second._node;
		snap_propagated = it->second._propagated_nodes;
	}
	else {
		child_link = &_children[move];
		child = child_link->_node;
	}

	// Broken-edge guard: a pooled/stale lifecycle can hand back an edge whose
	// node (or its board) is gone. Descending used to be a guaranteed null
	// deref; skip with a trace instead so the search survives diagnostics.
	if (child == nullptr || child->_board == nullptr) {
		if (getenv("ERC_DEBUG") != nullptr) {
			std::cerr << "[ERC-broken-edge] move=(" << (int)move.start_row << "," << (int)move.start_col
				<< ")->(" << (int)move.end_row << "," << (int)move.end_col
				<< ") promo=" << (int)move.get_promo_piece()
				<< " flags=" << (int)move.flags
				<< " node=" << (void*)child
				<< " children=" << children_count()
				<< " got_moves=" << (int)_board->_got_moves
				<< " parent_fen=" << (_board != nullptr ? _board->to_fen() : string("<null>"))
				<< std::endl;
		}
		_iterations++;
		return;
	}
	InflightGuard _vloss(this, move);
	// #7 / B-1 - single threaded history; push the child position for the
	// duration of the recursion only, pop guaranteed on scope exit.
	PositionHistory& branch_history = *path_history;

	if (!g_tt_node_dag && !g_shared_tree && child_link && child_link->_propagated_nodes >= _nodes) {
		if constexpr (dag_debug)
			cout << "child nodes >= nodes in random exploration??? main position: " << _board->to_fen() << ", child position: " << child->_board->to_fen() << endl; // tree-only : faux sous DAG
	}

	// Child node count (shared: snapshot taken under lock above)
	const int initial_child_nodes = g_shared_tree ? snap_propagated : (child_link ? child_link->_propagated_nodes : 0);

	// #11 repetition: the child subtree may be SHARED (created through another
	// path). A child repeating a position of THIS path is not descended (cycle):
	// its value for this path is a draw, applied by backup_value below. Nothing
	// shared is written with a path-local value (see BackupResult).
	BackupResult child_res;
	if (g_tt_node_dag && position_is_draw_by_repetition(branch_history, *child->_board)) {
		g_dag_recheck_hits++;
		child_res.value = repetition_draw_eval();
		child_res.set = true;
	}
	else {
		// Explore the child (its evaluation is updated there)
		PathScope _ps(branch_history, *child->_board);
		child->grogros_zero(board_buffer, eval, alpha, beta, gamma, 1, quiescence_depth, network, &branch_history, 0, g_tt_node_dag ? &child_res : nullptr);
	}

	// Backup: the parent's value is its best child's value for this path
	backup_value(alpha, beta, false, g_tt_node_dag ? &branch_history : nullptr, move, child_res.set ? &child_res : nullptr, out);

	// Increase the node count. Bug 2 model A: under DAG, per-edge delta
	// clamped >=0 (the tree path's initial_child_nodes is ignored; a SHARED
	// child can shrink through another path/reset -> the tree delta underflows
	// negative). OFF: tree delta unchanged -> byte-identical.
	if (g_shared_tree) {
		if (g_tt_node_dag) _nodes += 1;
		else _nodes += child->_nodes - initial_child_nodes;
		NodeLock lk(this);
		if (_children.contains(move) && _children[move]._node != nullptr) {
			if (g_tt_node_dag) _children[move]._propagated_nodes += 1;
			else _children[move]._propagated_nodes = child->_nodes;
		}
	}
	else if (g_tt_node_dag) {
		_nodes += 1;
		child_link->_propagated_nodes += 1;
	}
	else {
		_nodes += child->_nodes - initial_child_nodes;
		child_link->_propagated_nodes = child->_nodes;
	}

	if (!g_tt_node_dag && _nodes <= 0) {
		cout << "negative nodes in explore_random_child???" << endl;
	}

	if (!g_tt_node_dag && child->_nodes <= 0) {
		cout << "negative nodes in explore_random_child child???" << endl;
	}

	// Increase the iteration count
	_iterations++;
}

// MCTS-Solver step. Only game results proven at real game-over leaves are
// used (never path-local repetition draws), so a proof holds on every path
// and survives DAG sharing. A child proven winning for the side to move
// proves the node; otherwise every legal move expanded and proven proves a
// draw (if one is drawn) or a loss. The node value needs no change: the
// argmax backup already picks the mate-scale or drawn child.
void Node::solver_update() {
	if (_board == nullptr || _board->_got_moves <= 0)
		return;
	const int color = _board->get_color();
	int proven_children = 0;
	bool has_draw = false;
	int8_t result = 0;
	{
		NodeLock lk(this);
		for (auto const& [m, link] : _children) {
			const Node* c = link._node;
			if (c == nullptr || c->_proven == 0)
				continue;
			if (c->_proven == color) {
				result = (int8_t)color;
				break;
			}
			proven_children++;
			if (c->_proven == 2)
				has_draw = true;
		}
	}
	if (result == 0 && proven_children == _board->_got_moves)
		result = has_draw ? 2 : (int8_t)-color;
	if (result == 0)
		return;
	_proven = result;
	if (this != g_solver_root) {
		_can_explore = false;
		_fully_explored = true;
	}
}

// Backs up the node value from its children (see BackupResult). path == nullptr:
// tree behaviour (stored child values only). Under the DAG two values are
// computed: the value for THIS path (children repeating a path position count
// as draws, `over` replaces the descended child) goes up through `out`; the node
// stores the value given by the stored values of its children. Storing anything
// that depends on the path made the shared values drift between two refreshes: a
// won node reached through its own winning continuation was stored as a draw, a
// position held by repetition as won (docs/FINE70-CLOCK-2912.md).
Move Node::backup_value(double alpha, double beta, bool consider_standpat, const PositionHistory* path, const Move& over_move, const BackupResult* over, BackupResult* out) {
	if (g_mcts_solver && _proven == 0)
		solver_update();

	// B-15: a side in check has no stand pat. Its value is its best evasion,
	// never a floor from its own earlier (static or shallower) value. Only once every evasion
	// has a child: a node valued from the table has none, and one losing evasion out of four
	// made it a mate (docs/MATE-DISTANCE-3012.md).
	if (_board->_player_in_check && children_count() == (size_t)_board->_got_moves)
		consider_standpat = false;

	// Evaluation of a child replacing its stored one, nullptr when there is none
	auto substitute = [&](const Move& m, Node* c, bool local) -> const Evaluation* {
		if (!local) return stored_child_eval(path, c);
		return over != nullptr && m == over_move ? &over->value : path_child_eval(path, c);
	};

	// Best child, for the path (local) or for the value to store
	bool path_matters = false; // a child has another value on this path than the stored one
	auto pick = [&](bool local) -> Move {
		const int color = _board->get_color();
		long long best_value = LLONG_MIN;
		Move best;
		NodeLock vlock(this);
		for (auto const& [m, link] : _children) {
			if (link._node == nullptr) continue;
			const int stored = link._node->_deep_evaluation._value;
			const Evaluation* e = substitute(m, link._node, local);
			if (e != nullptr && e->_value != stored) path_matters = true;
			const long long v = (long long)(e != nullptr ? e->_value : stored) * color;
			if (v > best_value) {
				best_value = v;
				best = m;
			}
		}
		const Evaluation& standpat = (g_standpat_mode == 1 && _static_evaluation._evaluated) ? _static_evaluation : _deep_evaluation;
		if (consider_standpat && (best.is_null_move() || standpat._value * color >= value_from_child((int)best_value * color, _board->_player) * color))
			return Move();
		return best;
	};
	auto best_child = [&](bool local) -> Move {
		if (g_search_value_propagation) return pick(local);
		path_matters = path != nullptr;
		return get_best_score_move(alpha, beta, consider_standpat, -100, path, over_move, local && over != nullptr ? &over->value : nullptr, !local);
	};
	auto value_of = [&](const Move& m, bool local) -> Evaluation {
		NodeLock lk(this);
		Node* const c = _children.find(m)->second._node;
		const Evaluation* e = substitute(m, c, local);
		return evaluation_from_child(e != nullptr ? *e : c->_deep_evaluation, _board->_player);
	};

	const Move local_move = best_child(true);
	// Stand pat (or NaN scores): the node keeps its own value
	if (local_move.is_null_move() && g_standpat_mode == 1 && _static_evaluation._evaluated)
		_deep_evaluation = _static_evaluation;
	const Evaluation local_value = local_move.is_null_move() ? _deep_evaluation : value_of(local_move, true);
	const Move stored_move = path_matters ? best_child(false) : local_move;
	if (!stored_move.is_null_move())
		_deep_evaluation = value_of(stored_move, false);

	// The value for the path is kept with the path it belongs to
	_has_path_value = local_value._value != _deep_evaluation._value;
	if (_has_path_value) {
		_path_value = local_value;
		_path_sig = g_path_hash;
	}
	if (out != nullptr) {
		out->value = local_value;
		out->set = true;
	}

	// #11 Plan A - write-back of the refined value (never a path-local draw).
	// side-to-move like the quiescence stores, otherwise the sign is flipped for Black.
	if (g_tt_main_search && !stored_move.is_null_move() && !_is_terminal && !_q_path_tainted && _deep_evaluation._evaluated) {
		transposition_table.store(_board->_zobrist_key,
			_deep_evaluation._value * _board->get_color(),
			tt_writeback_depth(_nodes), TT_EXACT, _deep_evaluation.uncertainty_byte());
	}
	return local_move;
}

bool Node::mates_now(const ChildLink& link) const {
	return _board != nullptr && link._node != nullptr && link._node->_is_terminal
		&& 2LL * link._node->_deep_evaluation._value * _board->get_color() > (long long)mate_value;
}

// Display continuation: July design (most explored, ties by searched value,
// proven terminal wins first) with the August 2026 fallback (value-argmax)
// ONLY when nothing was explored (stand-pat-ranked nodes). A raw
// value-argmax walk trusts unvisited deep spikes and displays ghost second
// moves (e.g. a 1-visit flashy check over the well-explored recapture).
Move Node::get_display_continuation_move() const {
	Move best_move = Move();
	long long best_visits = -1;
	long long best_val = LLONG_MIN;
	bool proven_win = false;
	const int node_color = _board != nullptr ? _board->get_color() : 1;
	for (auto const& [move, link] : _children) {
		if (!link._node) continue;
		const long long v = (long long)link._chosen_iterations;
		const long long val = (long long)link._node->_deep_evaluation._value * node_color;
		if (link._node->_is_terminal && val > 0 && 2 * val > mate_value && val > best_val) {
			best_val = val;
			best_move = move;
			best_visits = v;
			proven_win = true;
			continue;
		}
		if (proven_win) continue; // a proven win already leads
		if (v > best_visits || (v == best_visits && val > best_val)) {
			best_visits = v;
			best_val = val;
			best_move = move;
		}
	}
	if (!proven_win && !best_move.is_null_move() && best_visits == 0) {
		// Nothing explored: August fallback (stand-pat case).
		long long fb_val = LLONG_MIN;
		Move fb_move;
		for (auto const& [move, link] : _children) {
			if (!link._node) continue;
			const long long val = (long long)link._node->_deep_evaluation._value * node_color;
			if (val > fb_val) {
				fb_val = val;
				fb_move = move;
			}
		}
		if (!fb_move.is_null_move()) best_move = fb_move;
	}
	return best_move;
}

// Returns the most explored child
Move Node::get_most_explored_child_move() {
	int max = -1;

	// Simple sort, ties are not broken
	Move best_move = Move();

	// A proven win buried in a zero-visit terminal child must still be played:
	// the UCT loop never credits _chosen_iterations to terminal children
	// (_can_explore=false excludes them from move_to_play by design - there is
	// nothing to refine behind a game-over position), so a mate-in-1 sits at 0
	// visits while quiet branches rack up thousands (BackRankMateIn1: Ra8#
	// val=+99900000 at 0 visits vs Ra7 at 2305). When a terminal child's value
	// is mate-scale FOR US, play it now; the largest value encodes the
	// shortest mate ((mate_value - D*mate_ply) encoding).
	Move proven_win_move = Move();
	int proven_win_value = 0;
	const bool has_board = _board != nullptr;
	const int node_color = has_board ? _board->get_color() : 1;

	// Solver: a move proven losing is only played when every move is
	int max_unlost = -1;
	Move best_unlost = Move();

	for (auto const& [move, child_link] : _children) {
		if (child_link._node == nullptr) continue; // shared-tree claim placeholder
		if (child_link._chosen_iterations > max) {
			max = child_link._chosen_iterations;
			best_move = move;
		}
		if (g_mcts_solver && has_board && child_link._node->_proven != -node_color && child_link._chosen_iterations > max_unlost) {
			max_unlost = child_link._chosen_iterations;
			best_unlost = move;
		}

		if (has_board && child_link._node != nullptr && (child_link._node->_is_terminal || (g_mcts_solver && child_link._node->_proven == node_color))) {
			const int child_value = child_link._node->_deep_evaluation._value * node_color;
			if (child_value > proven_win_value && 2 * child_value > mate_value) {
				proven_win_value = child_value;
				proven_win_move = move;
			}
		}
	}

	if (!proven_win_move.is_null_move())
		return proven_win_move;

	Move chosen = !best_unlost.is_null_move() ? best_unlost : best_move;

	// OPTI_ROOT_ROBUST (docs/ROOT-CHOICE.md): among the children with enough
	// visits, play the best value instead of the most visited.
	if (g_root_robust_frac > 0.0 && has_board && !chosen.is_null_move()) {
		const int lead_visits = _children.find(chosen)->second._chosen_iterations;
		int best_value = INT_MIN;
		for (auto const& [move, child_link] : _children) {
			if (child_link._node == nullptr || child_link._node->_is_terminal) continue;
			if (g_mcts_solver && child_link._node->_proven == -node_color) continue;
			if (child_link._chosen_iterations < g_root_robust_frac * lead_visits) continue;
			const int value = child_link._node->_deep_evaluation._value * node_color;
			if (value > best_value) {
				best_value = value;
				chosen = move;
			}
		}
	}

	// Terminal children get no visits, so a terminal draw (insufficient material,
	// stalemate) or a threefold repetition never shows in _chosen_iterations. An
	// exact value that beats the value of the most visited move must be played.
	// Threefold uses the game history held by the root board.
	if (has_board && !chosen.is_null_move()) {
		const auto chosen_it = _children.find(chosen);
		if (chosen_it != _children.end() && chosen_it->second._node != nullptr) {
			const int v_chosen = chosen_it->second._node->_deep_evaluation._value * node_color;
			Move exact_move = Move();
			int exact_value = 0;
			for (auto const& [move, child_link] : _children) {
				if (child_link._node == nullptr) continue;
				int value;
				if (child_link._node->_is_terminal) {
					value = child_link._node->_deep_evaluation._value * node_color;
				} else if (child_link._node->_board != nullptr) {
					const auto h = _board->_positions_history.find(child_link._node->_board->_zobrist_key);
					if (h == _board->_positions_history.end() || h->second < 2) continue;
					value = 0;
				} else {
					continue;
				}
				if (exact_move.is_null_move() || value > exact_value) {
					exact_value = value;
					exact_move = move;
				}
			}
			if (!exact_move.is_null_move() && exact_value > v_chosen)
				return exact_move;
		}
	}

	return chosen;
}

// Free-list recycling of a detached node and its board (spec section 5).
// Guard: buffer index (>=0) and not during a global reset.
void recycle_detached_node(Node* node) {
	if (node == nullptr)
		return;

	// #11 Plan B - a detached, recycled node must no longer be reachable
	// through node_map (dangling pointer / resurrection). Erase the entry only
	// if it really points at THIS node (a miss may have rewritten it).
	// Use _saved_zobrist because reset_board() already zeroed _zobrist_key.
	if (g_tt_node_dag && node->_board != nullptr) {
		const auto it = node_map.find(node->_saved_zobrist);
		if (it != node_map.end() && it->second == node) {
			node_map.erase(it);
		}
	}

	Board* board = node->_board;
	// Home-arena routing: the node/board may come from another thread's
	// arena (GUI worker builds, main thread recycles). Freeing into the
	// caller's buffer would double-allocate the slot (aliasing corruption).
	if (board != nullptr && board->_buffer_index >= 0 && board->_home_boards != nullptr && !board->_home_boards->_bulk_resetting)
		board->_home_boards->free_index(board->_buffer_index);

	if (node->_buffer_index >= 0 && node->_home_nodes != nullptr && !node->_home_nodes->_bulk_resetting)
		node->_home_nodes->free_index(node->_buffer_index);
}

// Resets a single node's own fields (non-recursive part).
static int free_unreachable_nodes(Node* root);
static void collect_unreachable_nodes(Node* root, std::vector<Node*>& out);
static void free_unreachable_node(Node* node);

void DeferredFree::detach_children(Node* parent, const Move* keep) {
	for (auto const& [m, link] : parent->_children) {
		if (keep != nullptr && m == *keep)
			continue;
		Node* child = link._node;
		if (child == nullptr)
			continue;
		child->_parent_count--;
		if (child->_parent_count <= 0)
			pending.push_back(child);
	}
}

bool DeferredFree::drain(Node* live_root, const std::atomic<bool>* running) {
	const bool sweep = !g_shared_tree && live_root != nullptr;
	while (true) {
		// Left by a stopped drain: nothing was allocated since, the list still holds
		while (!dead.empty()) {
			if (running != nullptr && dead.size() % 256 == 0 && !running->load(std::memory_order_acquire))
				return false;
			free_unreachable_node(dead.back());
			dead.pop_back();
		}
		if (pending.empty())
			return true;
		// One sweep for all the subtrees: walking them one by one cost several
		// times more, and left the cycles that span two of them
		const Node* const base = monte_node_buffer._nodes;
		for (Node* child : pending) {
			if (sweep && child >= base && child < base + monte_node_buffer._length)
				continue;
			if (child->_parent_count > 0)
				continue; // a former root still linked: not ours to free
			child->reset(true); // other arena: the sweep does not see it
			recycle_detached_node(child);
		}
		pending.clear();
		if (sweep)
			collect_unreachable_nodes(live_root, dead);
	}
}

static void reset_node_fields(Node* node) {
	node->_latest_first_move_explored = -1;
	node->_nodes = 0;
	node->_iterations = 0;
	node->_parent_count = 0;
	node->_n_parent_refs = 0;

	if (node->_board != nullptr) {
		node->_saved_zobrist = dag_key(*node->_board);
		node->_board->reset_board();
	}

	node->_initialized = false;
	node->_moves_unsorted = false;
	node->_is_terminal = false;
	node->_proven = 0;
	node->_can_explore = true;
	node->_time_spent = 0;
	node->_fully_explored = false;
	node->_static_evaluation.reset();
	node->_deep_evaluation.reset();
	node->_quiescence_depth = 0;
	node->_is_active = false;
	node->_is_stand_pat_eval = true;
	node->_has_path_value = false;
	node->_q_path_tainted = false;
}

// Arenas full: collapses the subtrees of the nodes visited fewer than
// min_iterations times, so the search keeps expanding (the tree used to stop
// growing for good once an arena was full). A collapsed node keeps its value
// and becomes a leaf again (re-expanded if the search comes back to it).
// Nodes no longer referenced are recycled with the reset() bookkeeping
// (parent counts); cycles left unreachable wait for the next full reset.
// The root is never freed. Returns the number of nodes recycled.
static int collapse_light_subtrees(Node* root, int min_iterations) {
	Node* const base = monte_node_buffer._nodes;
	const int length = monte_node_buffer._length;
	auto slot = [&](const Node* p) -> int { return (p >= base && p < base + length) ? (int)(p - base) : -1; };

	thread_local std::vector<char> mark;
	mark.assign(length, 0);
	if (slot(root) >= 0) mark[slot(root)] = 1;

	// Light nodes with children, found by a walk over the heavy part
	std::vector<Node*> stack{ root };
	std::vector<Node*> light;
	while (!stack.empty()) {
		Node* p = stack.back();
		stack.pop_back();
		for (auto const& [m, link] : p->_children) {
			Node* c = link._node;
			const int s = c != nullptr ? slot(c) : -1;
			if (s < 0 || mark[s] || !c->_is_active) continue;
			mark[s] = 1;
			if (c->_children.empty()) continue;
			if (c->_iterations < min_iterations) light.push_back(c);
			else stack.push_back(c);
		}
	}

	// Detach their children; free what nothing references any more
	std::fill(mark.begin(), mark.end(), 0);
	std::vector<Node*> worklist, to_recycle;
	auto release = [&](Node* c) {
		const int s = c != nullptr ? slot(c) : -1;
		if (s < 0 || c == root || !c->_is_active) return;
		c->_parent_count--;
		if (c->_parent_count <= 0 && !mark[s]) {
			mark[s] = 1;
			worklist.push_back(c);
		}
	};
	for (Node* c : light) {
		for (auto const& [m, link] : c->_children) release(link._node);
		c->_children.clear();
	}
	while (!worklist.empty()) {
		Node* x = worklist.back();
		worklist.pop_back();
		for (auto const& [m, link] : x->_children) release(link._node);
		x->_children.clear();
		reset_node_fields(x);
		to_recycle.push_back(x);
	}
	for (Node* x : to_recycle) recycle_detached_node(x);
	int freed = (int)to_recycle.size();

	// Cycles inside a detached subtree keep their parent counts above 0 and no
	// later reset can reach them (leak)
	freed += free_unreachable_nodes(root);
	return freed;
}

// Lists every active node of this thread's node arena that `root` no longer
// reaches (detached subtrees, cycles included).
static void collect_unreachable_nodes(Node* root, std::vector<Node*>& out) {
	Node* const base = monte_node_buffer._nodes;
	const int length = monte_node_buffer._length;
	auto slot = [&](const Node* p) -> int { return (p >= base && p < base + length) ? (int)(p - base) : -1; };
	thread_local std::vector<char> mark;
	mark.assign(length, 0);
	if (slot(root) >= 0) mark[slot(root)] = 1;
	std::vector<Node*> stack{ root };
	std::unordered_set<Node*> foreign; // live nodes of another arena: walked too
	while (!stack.empty()) {
		Node* p = stack.back();
		stack.pop_back();
		for (auto const& [m, link] : p->_children) {
			Node* c = link._node;
			if (c == nullptr || !c->_is_active) continue;
			const int s = slot(c);
			if (s < 0 ? !foreign.insert(c).second : mark[s] != 0) continue;
			if (s >= 0) mark[s] = 1;
			stack.push_back(c);
		}
	}
	for (int s = 0; s < length; s++) {
		Node* x = base + s;
		if (!mark[s] && x->_is_active && x->_buffer_index >= 0)
			out.push_back(x);
	}
}

// Frees one node of that list. Its edges die with it: a child still reachable
// keeps an exact parent count, a child already freed is inactive.
static void free_unreachable_node(Node* node) {
	for (auto const& [m, link] : node->_children)
		if (link._node != nullptr && link._node->_is_active) link._node->_parent_count--;
	node->_children.clear();
	reset_node_fields(node);
	recycle_detached_node(node);
}

static int free_unreachable_nodes(Node* root) {
	std::vector<Node*> unreachable;
	collect_unreachable_nodes(root, unreachable);
	for (Node* x : unreachable)
		free_unreachable_node(x);
	return (int)unreachable.size();
}

// Frees about a quarter of the node arena (threshold raised x4 until enough
// is freed). g_arena_pruning false (OPTI_NO_PRUNE=1) keeps the old
// refine-only behaviour.
bool g_arena_pruning = getenv("OPTI_NO_PRUNE") == nullptr;
bool prune_full_arenas(Node* root) {
	if (!g_arena_pruning || g_shared_tree || !monte_node_buffer._init)
		return false;
	const int target = max(1, monte_node_buffer._length / 4);
	int freed = 0;
	for (long long t = 4; t <= max(4LL, (long long)root->_iterations) && freed < target; t *= 4)
		freed += collapse_light_subtrees(root, (int)min(t, (long long)INT_MAX));
	g_pruned_nodes += freed;
	// Freeing only a handful of nodes would refill at once and walk the whole
	// tree again on every iteration: that counts as a failure (retry later)
	return freed >= target / 8;
}

// Resets the node and its children, and deletes them all.
// Uses an explicit worklist to avoid stack overflow on deep trees.
// Cycle-safe: under DAG the graph has diamonds AND cycles (repeated
// positions link back). parent_count decrements alone loop forever on
// cycles (and blow up combinatorially on diamonds), so each node is
// processed exactly once via a visited set. Correct for FULL-subtree
// resets (every reachable edge dies with the walk).
void Node::reset(bool recursive) {
	reset_node_fields(this);

	if (recursive) {
		// TD-011: snapshot reachability BEFORE the walk clears maps (cycle
		// collection needs the live edge set; a post-walk traversal cannot
		// pass walked nodes' cleared maps to reach stranded residue). Over
		// every arena: the root may live in another arena than its tree (GUI:
		// root in the main thread arena, tree built by the worker thread),
		// and a reset limited to the root's arena leaked the worker's cycles.
		std::unordered_set<Node*> pre_reach;
		{
			std::vector<Node*> cst{ this };
			while (!cst.empty()) {
				Node* cur = cst.back(); cst.pop_back();
				for (auto const& [mm, ll] : cur->_children) {
					Node* ch = ll._node;
					if (ch == nullptr || !ch->_is_active || ch->_buffer_index < 0 || ch->_home_nodes == nullptr) continue;
					if (pre_reach.insert(ch).second) cst.push_back(ch);
				}
			}
		}
		// Worklist of nodes whose subtrees need resetting.
		// Recycle list preserves bottom-up order (children before parents).
		thread_local vector<Node*> worklist;
		thread_local vector<Node*> to_recycle;
		thread_local unordered_set<Node*> seen;
		worklist.clear();
		to_recycle.clear();
		seen.clear();
		seen.insert(this);

		// Seed: queue this node's direct children.
		for (auto const& [_, child_link] : _children) {
			if (child_link._node == nullptr) {
				continue;
			}

			child_link._node->_parent_count--;

			if (child_link._node->_parent_count <= 0 && seen.insert(child_link._node).second) {
				worklist.push_back(child_link._node);
			}
		}

		// Iteratively reset the entire subtree.
		while (!worklist.empty()) {
			Node* node = worklist.back();
			worklist.pop_back();

			reset_node_fields(node);

			// Queue this node's own children.
			for (auto const& [child_move, child_link] : node->_children) {
				if (child_link._node == nullptr) {
					continue;
				}

				child_link._node->_parent_count--;

				if (child_link._node->_parent_count <= 0 && seen.insert(child_link._node).second) {
					worklist.push_back(child_link._node);
				}
			}

	node->_children.clear();
	node->_mtx.clear(std::memory_order_relaxed);
			to_recycle.push_back(node);
		}

		// Recycle in reverse order: deepest nodes first, then parents.
		for (auto it = to_recycle.rbegin(); it != to_recycle.rend(); ++it) {
			recycle_detached_node(*it);
		}

		// TD-011 phase 2 - cycle collection. The count-gated walk above
		// deadlocks on reference cycles (DAG back-edges): books stay balanced
		// so no counter ever trips, yet nothing drains. Residue = pre-walk
		// reachability minus recycled. Keep the closed subset with no live
		// edge crossing to survivors (fixpoint) and free it with the same
		// slot hygiene as recycling. Referrers are searched in every arena
		// holding residue, plus the root's.
		for (Node* n : to_recycle) pre_reach.erase(n);
		pre_reach.erase(this);
		if (!pre_reach.empty()) {
			std::unordered_set<NodeBuffer*> arenas;
			for (Node* n : pre_reach) arenas.insert(n->_home_nodes);
			if (_buffer_index >= 0 && _home_nodes != nullptr) arenas.insert(_home_nodes);
			std::unordered_map<Node*, int> ext_in;
			std::vector<std::pair<Node*, Node*>> iedges;
			std::unordered_map<Node*, std::vector<Node*>> rev;
			for (NodeBuffer* a : arenas) {
				if (a == nullptr || !a->_init || a->_nodes == nullptr) continue;
				for (int j = 0; j < a->_length; j++) {
					Node* cand = &a->_nodes[j];
					if (!cand->_is_active || cand->_children.empty()) continue;
					const bool cand_in = pre_reach.count(cand) > 0;
					for (auto const& [mm, ll] : cand->_children) {
						Node* t = ll._node;
						if (t == nullptr || !t->_is_active || pre_reach.count(t) == 0) continue;
						if (cand_in) { iedges.emplace_back(cand, t); rev[t].push_back(cand); }
						else ext_in[t]++;
					}
				}
			}
			// Queue-cascade closed set: drop members touching survivors.
			std::unordered_set<Node*> dropped;
			std::vector<Node*> q;
			auto drop = [&](Node* n) { if (dropped.insert(n).second) q.push_back(n); };
			for (Node* n : pre_reach) {
				const auto e = ext_in.find(n);
				if (e != ext_in.end() && e->second > 0) { drop(n); continue; }
				// A referrer may live in an arena the scan above does not cover
				// (GUI: the old root in the main thread arena, the tree in the
				// worker's). More parents than residue in-edges = referenced from
				// outside: never collect it. Freeing it here freed the GUI's new
				// root (a transposition of a recycled sibling) and its board.
				const auto r = rev.find(n);
				if (n->_parent_count > (r == rev.end() ? 0 : (int)r->second.size())) { drop(n); continue; }
				for (auto const& [mm, ll] : n->_children) {
					Node* t = ll._node;
					if (t == nullptr || !t->_is_active) continue;
					if (pre_reach.count(t) == 0) { drop(n); break; }
				}
			}
			while (!q.empty()) {
				Node* n = q.back(); q.pop_back();
				const auto it = rev.find(n);
				if (it != rev.end()) for (Node* r : it->second) drop(r);
				for (auto const& [mm, ll] : n->_children) {
					Node* t = ll._node;
					if (t == nullptr || !t->_is_active || pre_reach.count(t) == 0) continue;
					drop(t);
				}
			}
			auto collected = [&](Node* n) { return pre_reach.count(n) > 0 && dropped.count(n) == 0; };
			// Survivor bookkeeping: edges from collected members vanish with them
			for (auto const& [a, b2] : iedges) {
				if (!collected(a)) continue;
				if (!b2->_is_active || collected(b2)) continue;
				b2->_parent_count--;
			}
			// Free the closed set (mirror recycle_detached_node hygiene).
			long long ncoll = 0;
			for (Node* m : pre_reach) {
				if (!collected(m)) continue;
				if (g_tt_node_dag && m->_board != nullptr) {
					const auto it = node_map.find(dag_key(*m->_board));
					if (it != node_map.end() && it->second == m) node_map.erase(it);
				}
				Board* b = m->_board;
				if (b != nullptr && b->_buffer_index >= 0 && b->_home_boards != nullptr && !b->_home_boards->_bulk_resetting)
					b->_home_boards->free_index(b->_buffer_index);
				m->_is_active = false;
				if (b != nullptr) b->_is_active = false;
				m->_mtx.clear(std::memory_order_relaxed);
				if (m->_buffer_index >= 0 && m->_home_nodes != nullptr && !m->_home_nodes->_bulk_resetting)
					m->_home_nodes->free_index(m->_buffer_index);
				ncoll++;
			}
			if (ncoll > 0)
				cout << "[reset] cycle-collected " << ncoll << " nodes" << endl;
		}
	}

	_children.clear();
}

// Returns the exploration variations
string Node::get_exploration_variants(const double alpha, const double beta, bool main, bool quiescence, int max_depth, PositionHistory* chain) {

	// Guard against transposition cycles
	if (max_depth <= 0) {
		return "...";
	}

	// End of the variation: stop AND SAY SO (a silent stop reads as "never
	// a draw"). Search terminals use the search rule (twofold); the game
	// declaration (threefold) lives in the game flow.
	if (_board->_game_over_value) {
		if (_board->_game_over_value == draw) return " 1/2-1/2";
		if (_board->_game_over_value == white_win) return " 1-0";
		if (_board->_game_over_value == black_win) return " 0-1";
		return "";
	}

	// #11 Plan B - stops the displayed line on a transposition/repetition.
	// Under DAG _children is a graph and can loop back: without this the
	// variation unrolls to the max_depth cap (500) -> giant variations and a
	// very slow GUI (refreshing every ~3-4 s). Same idiom as get_main_depth;
	// one chain PER line (copied per child at the main node, threaded along a
	// single line). Without DAG no key ever repeats -> display strictly
	// -> affichage strictement inchange.
	PositionHistory local_chain;
	PositionHistory* c = chain != nullptr ? chain : &local_chain;
	// Seed the displayed line with the game prefix (same as search): a repeat
	// already seen in the game is one occurrence closer to threefold here.
	if (chain == nullptr) local_chain = _board->_positions_history;
	_board->get_zobrist_key();
	// Cut at the real draw: threefold (FIDE) under DAG; twofold = historical
	// historique quand OFF -> strictement byte-identique (count+1>=limite,
	// same shape as position_is_draw_by_repetition).
	const auto _ch_it = c->find(_board->_zobrist_key);
	const int _ch_seen = _ch_it != c->end() ? static_cast<int>(_ch_it->second) : 0;
	const uint8_t _disp_limit = g_tt_node_dag ? display_repetition_limit : search_repetition_limit;
	// Line-start frame (outermost call, chain == nullptr): the current
	// position is already counted in the seeded game history, so the
	// displayed occurrence must NOT double-count it (else every FEN-loaded
	// root with DAG OFF, and every repeated root with DAG ON, collapses to
	// " 1/2-1/2"). Cut only on a genuinely reached limit. Deeper frames keep
	// the +1 (a new occurrence down the line).
	const bool _line_start = (chain == nullptr);
	if ((_line_start ? _ch_seen >= _disp_limit : _ch_seen + 1 >= _disp_limit)) {
		// Bounded detail: WHERE the displayed line loops back (depth reached
		// before the cycle). Quantifies the "near-infinite variations" on the
		// display side. Guarded by g_tt_node_dag: OFF -> tree threshold unchanged.
		if (g_tt_node_dag) {
			g_dag_variant_cuts++;
			if (dag_dbg_take()) {
				cout << "[DAG] variant-cut depth_left=" << max_depth
				     << " key=" << std::hex << _board->_zobrist_key << std::dec
				     << " @ " << _board->to_fen() << endl;
			}
		}
		// Third occurrence on the displayed line = real threefold: SAY the
		// draw instead of cutting silently (the user asked to SEE nulles).
		return " 1/2-1/2";
	}
	(*c)[_board->_zobrist_key]++;

	string variants;

	// If there are explored moves
	if (children_count() > 0) {

		// At the main node, display every variation
		if (main) {
			// TODO: improve this sort

			// Sort the children by GrogrosZero iteration count, the moves that mate at once first
			// REVIEW: check whether the vector is too slow
			vector<pair<int, Move>> children_iterations;

			for (auto const& [move, child_link] : _children) {
				children_iterations.emplace_back(mates_now(child_link) ? INT_MIN : -child_link._chosen_iterations, move); // Negated to sort in descending order
			}

			std::ranges::sort(children_iterations.begin(), children_iterations.end());

			// TODO: use the move score as a secondary sort key

			for (auto const& [sort_key, move] : children_iterations) {
				Node* child = _children[move]._node;
				const int child_chosen_iterations = _children[move]._chosen_iterations;
				const int child_iterations = child_chosen_iterations;
				const bool new_quiescence = !quiescence && child_iterations == 0 && sort_key != INT_MIN;

				string child_variants;
				child_variants.reserve(1024);

				char buf[128];

				// Ligne 1 : move + variant
				if (new_quiescence)
					child_variants += '(';

				child_variants += to_string(_board->_moves_count);
				child_variants += _board->_player ? ". " : "... ";
				child_variants += _board->move_label(move, true);
				child_variants += child->children_count() > 0 ? " " : "";
				PositionHistory child_chain = *c; // independent line: prefix copied, no cross-contamination between children
				child_variants += child->get_exploration_variants(alpha, beta, false, new_quiescence || quiescence, max_depth - 1, &child_chain);

				if (new_quiescence)
					child_variants += ')';

				child_variants += '\n';

				// Ligne 2 : Eval
				const Evaluation shown = evaluation_from_child(child->_deep_evaluation.shown(), _board->_player);
				const int confidence = 100 - static_cast<int>(100.0 * shown._uncertainty);
				snprintf(buf, sizeof(buf), "Eval: %s (%d%%) | %s | Score: %s\n",
					_board->evaluation_to_string(shown._value).c_str(),
					confidence,
					shown._wdl.to_string().c_str(),
					score_string(shown._avg_score).c_str()
				);
				child_variants += buf;

				// Ratio computations
				const int nodes = _nodes;
				const int child_nodes = child->_nodes;
				const int nodes_ratio = nodes == 0 ? 0 : child_nodes * 100 / nodes;

				const int iterations = _iterations;
				const int iterations_ratio = iterations == 0 ? 0 : child_iterations * 100 / iterations;
				const int chosen_iterations_ratio = iterations == 0 ? 0 : child_chosen_iterations * 100 / iterations;

				if (nodes == 0) {
					cout << "nodes == 0?? the bug is probably here..." << std::endl;
				}

				// Ligne 3 : stats
				snprintf(buf, sizeof(buf),
					"C: %s (%s%%) | I: %s (%s%%) | N: %s (%s%%) | D: %s | T: %s\n\n",
					int_to_round_string(child_chosen_iterations).c_str(),
					int_to_round_string(chosen_iterations_ratio).c_str(),
					int_to_round_string(child_iterations).c_str(),
					int_to_round_string(iterations_ratio).c_str(),
					int_to_round_string(child_nodes).c_str(),
					int_to_round_string(nodes_ratio).c_str(),
					int_to_round_string(child->get_main_depth(alpha, beta) + 1).c_str(),
					clock_to_string(child->_time_spent, true).c_str()
				);
				child_variants += buf;

				variants += child_variants;
			}

		}

		// Otherwise display only the continuation move: most explored
		// (ties: searched value), proven terminal wins first; value-argmax
		// fallback when unexplored (see get_display_continuation_move).
		Move best_move = get_display_continuation_move();
		{
			// Single-line continuation
			if (best_move.is_null_move()) {
				variants += "...";
			}
			else {
				const auto it = _children.find(best_move);
				if (it == _children.end() || !it->second._node) {
					variants += "...";
				}
				else {
					Node* best_child = it->second._node;
					const bool new_quiescence = !quiescence && best_child->_iterations == 0;
					variants += (new_quiescence ? "(" : "") + (_board->_player ? to_string(_board->_moves_count) + ". " : "") + _board->move_label(best_move, true) + (best_child->children_count() > 0 ? " " : "") + best_child->get_exploration_variants(alpha, beta, false, new_quiescence || quiescence, max_depth - 1, c) + (new_quiescence ? ")" : "");
				}
			}
		}
	}

	// If no move has been explored
	else {

		// Display the board evaluation at the end of the variation
		variants = "";
	}
	
	return variants;
}

// Returns the depth of the main variation
int Node::get_main_depth(const double alpha, const double beta, int max_depth, PositionHistory* chain) {
	if (max_depth <= 0) {
		return 0;
	}

	if (children_count() > 0) {
		// Same walk as the variant text (see get_display_continuation_move).
		Move main_move = get_display_continuation_move();

		if (main_move.is_null_move()) {
			return 0;
		}

		Node* main_child = _children[main_move]._node;

		if (main_child == nullptr) {
			return 0;
		}

		// #11 Plan B - stops the PV on a transposition/repetition. Under DAG the
		// best-move chain can loop back (it is a graph): without this
		// get_main_depth recurses to the max_depth=500 cap (observed 500/shallow
		// 500/peu profond observee). Idiome null-safe identique a grogros_zero :
		// call owns the chain history. Without DAG no key ever repeats -> same
		// result as before (byte-identical to the tree).
		PositionHistory local_chain;
		PositionHistory* c = chain != nullptr ? chain : &local_chain;
		_board->get_zobrist_key();
		(*c)[_board->_zobrist_key]++;
		main_child->_board->get_zobrist_key();
		// Same threshold as get_exploration_variants: threefold (FIDE) under DAG,
		// twofold when OFF -> displayed depth consistent with the variation text
		// and byte-identical to the tree when OFF.
		const auto _mc_it = c->find(main_child->_board->_zobrist_key);
		const int _mc_seen = _mc_it != c->end() ? static_cast<int>(_mc_it->second) : 0;
		const uint8_t _md_limit = g_tt_node_dag ? display_repetition_limit : search_repetition_limit;
		if (_mc_seen + 1 >= _md_limit) {
			return 0; // the PV reaches a repetition draw -> end of the variation
		}

		return main_child->get_main_depth(alpha, beta, max_depth - 1, c) + 1;
	}

	return 0;
}

// Destructor
Node::~Node() {
	//cout << "destructor not implemented" << endl;
	//for (int i = 0; i < children_count(); i++) {
	//	delete _children[i];
	//}
}

// Returns the number of iterations per second
int Node::get_ips() const {
	return static_cast<int>(_time_spent == 0 ? 0 : ((double)_iterations / (double)_time_spent * CLOCKS_PER_SEC));
}

// Quiescence search, integrated into the exploration
int Node::quiescence(BoardBuffer* board_buffer, Evaluator* eval, int depth, double search_alpha, double search_beta, int alpha, int beta, Network* network, bool evaluate_threats, int beta_margin, PositionHistory *path_history) {
	// Hard deadline sampling (throttled 1/1024 quiescence entries): past due
	// -> raise the abort flag; the move loop below + grogros_zero unwind.
	// Skipped entirely when no deadline is set (GUI/analysis: zero overhead).
	if (g_search_deadline != 0 && ((++g_qclock_check & 1023) == 0) && clock() > g_search_deadline)
		g_search_abort = true;
	// Backlog. Already implemented: no cutoff while in check, beta-cutoff margin,
	// delta pruning, emergency cutoff, threat-aware stand pat, late move reduction,
	// capture ordering (Board::sort_moves) and transposition reuse.

	// Pruning, still open:
	// - SEE filtering: reduce depth on bad captures, or skip them outright
	// - futility pruning
	// - history pruning
	// - stand-pat pruning, next to the alpha cut on the stand pat
	// - prune harder at low remaining depth (the delta factor is tunable)
	//
	// Move selection, still open:
	// - dedicated quiescence move generator (captures only) to go faster
	// - order check evasions best-first
	// - try the best quiet move first:
	//   https://medwinpublishers.com/OAJDA/an-optimization-method-for-quiescence-in-chess-playing-automata.pdf
	// - instead of captures only, take every move raising the eval by some factor,
	//   ordered by evaluation
	//
	// Depth, still open:
	// - check extensions are wired but disabled (check_extension is 0)
	// - should depth track branch importance rather than a fixed cap?
	// - lower base depth, extended only on the promising moves
	// - why does quiescence run so deep in endgames? it chains checks all the way
	// - apply the same work to minimal_quiescence

	// Problem positions under investigation, all reproduced from the GUI.
	//
	// Poor quiescence:
	//   1nb2rk1/r4ppp/p4q2/2p2N2/8/2bB1Q2/PPP2PPP/3RK2R w K - 0 18
	//   r1b2rk1/1p1p2pp/p3p3/2P1p3/nR1K1P2/6B1/P5PP/5B1R w - - 0 3
	//   4r3/4b1p1/p2B2k1/7p/1p4p1/1P6/P1P1RPP1/5K2 b - - 3 40 (no quiescence at all)
	//   3k4/3p1p2/5P2/8/3qP2P/8/PrPQ4/R4K2 b - - 0 33 (no quiescence at all)
	//   1r1q1r1k/2n4p/p2p1p1Q/2ppR3/7N/8/1PP1N1PP/5R1K b - - 0 24

	// Search stops before the end of the line:
	//   r3r3/P2k2pp/1Bb5/6N1/3P1n2/1Q1q4/PP3PPP/1KR5 w - - 3 27 (worse than stand pat?)
	//   1nb2rk1/r4ppp/p4q2/1Bp1bN2/8/2N2Q2/PPP2PPP/3RK2R w K - 1 17 (after Bxc3)
	//   1r1q1r1k/2n4p/p2p1p1Q/2ppn3/7N/4R3/1PP1N1PP/5R1K w - - 1 24 (after Rxe5)
	//   3k4/3p1p2/5P2/8/3qP2P/8/PrPQ1R2/R3K1r1 w Q - 4 32
	//
	// Mate not seen:
	//   2bk1r2/4b1Qp/8/1P6/3P4/1qp5/4NPPP/R1K2B1R b - - 0 25 (misses #2: Qb2+ Kd1 Qd2#)
	//   r1bqr1k1/1pp2p2/p3p1BQ/2Pn4/3P4/P1P4P/5PP1/1R2R1K1 w - - 5 27 (misses #2)
	//   r1bqr1k1/1pp2p1Q/p3p1B1/2Pn4/3P4/P1P4P/5PP1/1R2R1K1 b - - 6 27 (does not show #1)
	//   1knr4/8/Qp3R1p/1N1r4/1P4p1/5P2/6PP/R6K b - - 0 36 (does not consider Rd1+)
	//   r1bqr2k/1pp2p1B/p3p2Q/2Pn4/3P4/P1P4P/5PP1/1R2R1K1 w - - 3 26 (pruning suspected)
	//
	// Evaluation questioned, cause not yet isolated:
	//   2brr2k/1ppqbppB/p6p/2PP4/1n6/4B2P/3N1PP1/RQ2R1K1 w - - 1 27 (add hanging pieces?)
	//   2rqr1k1/pNbnnpp1/2p1p1p1/P2pP3/Q2P4/B1P4P/4BPP1/RR4K1 b - - 6 22 (queen threatened on d8)
	//   r4rk1/ppp2ppp/2nq1b2/2n5/2Pp4/2NBQ2P/PP1B1PP1/R3R1K1 w - - 0 16
	//   rnbqkbnr/pp2pppp/2p5/3p4/3PP3/8/PPP2PPP/RNBQKBNR w KQkq - 0 3
	//   r1bqk2r/ppp2ppp/1b6/1P1nP3/2B5/5P2/P5PP/RNBQK1NR b KQkq - 0 10
	//   rnb2bnr/ppp1pppp/2k1q3/8/8/3B4/PPPP1PPP/RNB1K1NR w KQ - 0 4
	//
	// Perpetual-check and draw test positions:
	//   3Q4/5pkp/2p1p3/2p1P1pq/5P2/4K3/6PP/2r5 w - - 2 5
	//   3k4/3p4/8/8/3q4/8/3Q1R2/4K1r1 w - - 4 32

	// The node board has been evaluated at least once
	if (_nodes <= 0) {
		_nodes = 1;
	}

	// Computation time
	const clock_t begin_monte_time = clock();

	SerializeGuard _ser_q(true);

	QCOUNT(entries);

	// Node initialisation
	// The time split is only printed under OPTI_QSTATS: skip the clock reads otherwise
	const auto t_qinit0 = g_qstats_on ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
	init_node();
	if (g_qstats_on)
		g_t_qinit += std::chrono::duration<double>(std::chrono::steady_clock::now() - t_qinit0).count();

	// #7 / B-1 - null-safe path history (appel manuel quiescence via main_gui.h) :
	// a local history owned for the WHOLE duration of the call. It must be declared
	// at function scope (never per move, otherwise path_history dangles on the
	// destroyed local of the previous iteration). Same idiom as grogros_zero.
	// Search path: path_history is always non-null -> no-op.
	PositionHistory local_path_history;
	if (path_history == nullptr) {
		path_history = &local_path_history;
	}

	// Side to move
	int color = _board->get_color();

	// Evaluate the position
	if (!_static_evaluation._evaluated) {
		QCOUNT(static_evals);
		const auto t_qeval0 = g_qstats_on ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
		evaluate_position(eval, false, network, true);
		if (g_qstats_on)
			g_t_qeval += std::chrono::duration<double>(std::chrono::steady_clock::now() - t_qeval0).count();
	}
	else if (!_is_terminal) {
		// Terminal nodes keep their stamped mate/draw deep evaluation:
		// overwriting it with the static value hides mates from selection
		// and score (e.g. Qg7# sat at 1 visit with deep=+1123 while a
		// longer mate hogged 90k+ visits).
		_deep_evaluation = _static_evaluation;
	}

	_quiescence_depth = depth;

	// If the game is over
	if (_is_terminal) {
		QCOUNT(terminal);
		_nodes = 1;
		_iterations = 1;
		_time_spent += clock() - begin_monte_time;

		return _deep_evaluation._value * color;
	}

	// Stand pat
	const int stand_pat = _deep_evaluation._value * color;
	const int original_alpha = alpha;
	// Path-local repetition draws seen below this node so far (see g_q_path_draws)
	const uint32_t q_path_draws_at_entry = g_q_path_draws;

	// TT Probe
	const ZobristEntry* tt_entry = transposition_table.probe(_board->_zobrist_key);
	if (tt_entry != nullptr && tt_entry->_depth >= depth) {
		const int tt_eval = tt_entry->_eval;
		bool tt_cutoff = false;

		// A bound that cuts is kept as it was found, never replaced by the bound of the window: a
		// refuted move would tie with the best one, whose value is that bound (docs/MINIMAX-CHOICE-2912.md)
		if (tt_entry->_flag == TT_EXACT) {
			_deep_evaluation._value = tt_eval * color;
			tt_cutoff = true;
		}
		else if ((tt_entry->_flag == TT_BETA || tt_entry->_flag == TT_STANDPAT) && tt_eval >= beta) {
			// TT_STANDPAT = static lower bound: consumed exactly like TT_BETA (cutoff
			// only when tt_eval >= beta -> a sound fail-high). Never a window-independent
			// "exact" cutoff on a static evaluation (BUGFIXES #4).
			_deep_evaluation._value = tt_eval * color;
			tt_cutoff = true;
		}
		else if (tt_entry->_flag == TT_ALPHA && tt_eval <= alpha) {
			_deep_evaluation._value = tt_eval * color;
			tt_cutoff = true;
		}

		if (tt_cutoff) {
			// The cutoff only set _value. The derived fields (_wdl, _avg_score) still
			// came from the static evaluation: a parent inheriting this _deep_evaluation
			// saw an inconsistent evaluation (e.g. _value = mate but _avg_score from a
			// normal position), which skewed get_node_score. Recompute them from the
			// TT _value.
			// If _value is a mate score, get_WDL remixes it with _uncertainty and the
			// still-static _winnable_* (board.cpp:10061-10070) -> the score does not
			// converge to 0/1 (e.g. M4 displayed but score 0.934, confidence 87%).
			// Reset those fields the way the terminal path does (board.cpp:1575-1577).
			// #14: a value coming from a TT cutoff is a *searched* value, trusted enough
			// to stop the search. Its displayed score (_avg_score via get_WDL) must
			// derive from the TT _value, not from the *static* evaluation's _uncertainty
			// left in place (otherwise value and score diverge until re-exploration).
			// _uncertainty is forced to 0 for EVERY cutoff - the #1 v2 fix generalised
			// to the non-mate case, consistent with the terminal/mate/NN paths
			// (board.cpp:1558/1575/1592).
			// #1 v2 / #14: derived fields made consistent from the TT _value. The logic
			// is factored into tt_fixup_derived (reused by the main search's TT leaf,
			// #11 Plan A).
			tt_fixup_derived(_deep_evaluation, tt_entry->_uncertainty);

		transposition_table._stats._cutoffs++;
		_time_spent += clock() - begin_monte_time;
		QCOUNT(tt_cutoff);
		return tt_eval;
		}
	}

	// In check, so that variations do not end on a check
	const bool in_check = _board->_player_in_check;

	// Emergency cutoff: depth - 4
	if (depth <= -4) {
		transposition_table.store(_board->_zobrist_key, stand_pat, depth, TT_STANDPAT, _deep_evaluation.uncertainty_byte()); // #4 static lower bound
		_time_spent += clock() - begin_monte_time;
		QCOUNT(emergency);
		//cout << "emergency cutoff: " << _board->to_fen() << ", in_check: " << in_check << endl;
		return stand_pat;
	}

	// Depth exhausted, return the stand pat
	if (depth <= 0 && !in_check) {
		transposition_table.store(_board->_zobrist_key, stand_pat, depth, TT_STANDPAT, _deep_evaluation.uncertainty_byte()); // #4 static lower bound
		_time_spent += clock() - begin_monte_time;
		QCOUNT(depth_out);
		return stand_pat;
	}

	// Margin depending on the opponent threat, judged from the quiescence value on the opponent's turn
	if (evaluate_threats && !in_check && depth >= 2) {
		// Run a short quiescence to evaluate the threat
		// Disabled for performance: this spawns a full secondary quiescence search with Board copies per capture
		//int new_stand_pat = -evaluate_quiescence_threat(eval, 2, search_alpha, search_beta, -INT32_MAX, INT32_MAX, network); // REVIEW: should this search deeper?
		int new_stand_pat = stand_pat; // fallback: use static eval as threat estimate

		// The side to move has flipped, which itself shifts the evaluation slightly
		// 100 less margin
		new_stand_pat += 100;

		beta_margin = max(0, stand_pat - new_stand_pat);
	}

	const double total_beta = (double)beta + beta_margin;

	// FIXME: is it right to carry the beta margin down the whole depth?

	// No stand pat in check (B-15): the evasions decide the value
	if (!in_check && stand_pat >= total_beta) {
		transposition_table.store(_board->_zobrist_key, stand_pat, depth, TT_BETA, _deep_evaluation.uncertainty_byte()); // #5: store actual score, not beta
		_time_spent += clock() - begin_monte_time;
		QCOUNT(beta1);
		//cout << "beta cutoff1: " << stand_pat << " >= " << beta << " + " << beta_margin << endl;
		return stand_pat;
	}

	// TODO: try stand-pat pruning (futility pruning)
	//constexpr int standpat_pruning_threshold = 1000;

	//if (stand_pat + standpat_pruning_threshold <= alpha)
	//	_time_spent += clock() - begin_monte_time;
	//	return stand_pat;

	// Raise alpha if the static evaluation is higher
	if (stand_pat > alpha && !in_check) {
		alpha = stand_pat;
	}

	int move_index = 0;

	// Best score found: the value returned when nothing reaches alpha (fail-soft)
	int best_score = in_check ? -INT32_MAX : stand_pat;
	Move best_scored_move;

	// Buffers full, moves left: nothing is proved. In check alpha may still be the bound of the caller
	// (no limit, or a mate found elsewhere): returned as it is, the parent read and stored it as a mate.
	const auto unfinished = [&] { return max(alpha, stand_pat); };

	sort_pending_moves();

	// Capture-only local (no shared mutation)
	Move q_moves[max_moves];
	int q_count = 0;
	// Quiet checks only while depth >= OPTI_QCHECK_MIN_DEPTH (default 8: the first
	// three plies of the usual depth-10 quiescence; 0 = at every depth). Chained
	// quiet checks blew quiescence up once queens were on the board. 2026-10-15:
	// TIME-100 3665 -> 3846/5000 (b=94 c=275, chi2 87.8); NODES-500 alone 4052 -> 4016.
	const bool quiet_checks = depth >= g_qcheck_min_depth;
	for (int _qi = 0; _qi < _board->_got_moves; ++_qi) {
		const Move &qm = _board->_moves[_qi];
		if (in_check || qm.is_capture() || qm.is_promotion() || qm.is_checkmate() || (quiet_checks && qm.is_check())) q_moves[q_count++] = qm;
	}
	// Look at every capture
	for (int i = 0; i < q_count; i++) {
		QCOUNT(moves_looped);

		// Hard deadline: unwind promptly (alpha = sound fail-soft bound,
		// same convention as the buffer-full early exits below).
		if (g_search_abort) {
			_time_spent += clock() - begin_monte_time;
			QCOUNT(abort);
			return alpha;
		}

		// Move
		const Move move = q_moves[i];
		
		// Already explored?
		// Phase 6: in shared mode the unlocked pre-read is skipped (concurrent
		// insert/rehash makes even contains() unsafe); the claim below decides.
		bool already_explored = g_shared_tree ? false : _children.contains(move);

		// *** SHOULD THIS MOVE BE EXPLORED? ***

		// While in check, every move is explored
		const bool should_explore = in_check || move.is_capture() || move.is_promotion() || move.is_checkmate() || move.is_check();

		// *** EXPLORATION ***
		// Captures, checks and promotions are explored
		if (should_explore) {

			// Adjusted depth
			int new_depth = depth;

			// Depth extension on a check: forcing moves deserve the extra ply -
			// without it, sequences like Nxf7 Kxf7 Qf3+ Ke6 die one ply short of
			// the quiet move that proves the compensation.
			// Disabled (0): positive values cause unbounded recursion on long
			// checking sequences (each check adds +1, depth never decreases).
			// FIXME: re-enable with a proper cap (e.g. max_depth = initial quiescence_depth)
			const int check_extension = g_check_extension;
			new_depth += (move.is_check() && depth > 0) ? check_extension : 0;

		// H1 re-applied (TD-005): no LMR inside quiescence on captures —
		// captures must be resolved to a quiet position. The
		// `move_index * 2` formula skipped late captures entirely (with
		// depth=3, the 3rd capture got new_depth=-1 and was skipped).
		// Only non-capture checks get a gentle reduction when not in check.
		if (!move.is_capture() && !in_check) {
			new_depth -= move_index;
		}

		if (new_depth <= 0 && !in_check) {
			QCOUNT(moves_pruned_depth);
			continue; // Stop looking at moves once we are too deep
		}

			move_index++;
			
			// #7 / B-1 - single threaded history (no more per-move copy).
			// Repetition stays correct (Zobrist keys unique per reversible epoch);
			// balanced push/pop through PathScope below.
			PositionHistory& branch_history = *path_history;

			// Delta pruning (never on evasions: in check there is no stand pat to prune against)
			if (!move.is_checkmate() && !in_check) {

			constexpr int delta = 500;

			constexpr int piece_values[6] = { 100, 300, 300, 500, 900, 10000 }; // P, N, B, R, Q, K
			constexpr int promotion_value = 1000;
			constexpr int check_value = 500; // Value of a check

				// Quick estimate of what the move can bring
				int best_estimation = 0;

				// Promotion: add the promotion value
				if (move.is_promotion()) {
					best_estimation += promotion_value;
				}

				// Capture: add the value of the captured piece
				else if (move.is_capture()) {
					// En passant: the captured pawn is NOT on the target square.
					// Indexing with none(0)-1 wrapped to -1 and read out of bounds.
					const uint8_t captured = _board->_array[move.end_row][move.end_col];
					best_estimation += captured != none ? piece_values[(captured - 1) % 6] : piece_values[0];
				}

				// Check: add the check value
				else if (move.is_check()) {
					best_estimation += check_value;
				}

				if (stand_pat + best_estimation + delta < alpha) {
					QCOUNT(moves_pruned_delta);
					best_score = max(best_score, stand_pat + best_estimation + delta); // upper bound of the skipped move
					continue; // Skip this move
				}
			}

			// Phase 6 shared-tree claim (after prune-continues, before creation).
			// Another thread's placeholder => skip this move this visit.
			bool q_claimed = false;
			if (g_shared_tree) {
				NodeLock lk(this);
				auto it = _children.find(move);
				if (it == _children.end()) {
					_children[move] = ChildLink();
					q_claimed = true;
					already_explored = false;
				}
				else if (it->second._node == nullptr) {
					continue;
				}
				else {
					already_explored = true;
				}
			}
			
			// Create the child node
			Node *child = nullptr;
			ChildLink* child_link = (!g_shared_tree && already_explored) ? &_children[move] : nullptr;

			// If this move was already explored, but not completely
			if (already_explored) {
				if (g_shared_tree) {
					NodeLock lk(this);
					auto it = _children.find(move);
					child = (it != _children.end()) ? it->second._node : nullptr;
				}
				else {
					child = child_link->_node;
				}
				// position pushed for the duration of the recursion by the PathScope below
			}

			// Create a new node for this move
			else {
				// Take a slot in the buffer
				Board* new_board = board_buffer->get_first_free_board();

				// Buffer full
				if (new_board == nullptr) {
					_time_spent += clock() - begin_monte_time;
					// Release our shared-tree claim: a placeholder left behind is never
					// filled, the move stays unexplorable and threads spin on this node
					if (g_shared_tree && q_claimed) {
						NodeLock lk(this);
						auto it = _children.find(move);
						if (it != _children.end() && it->second._node == nullptr) _children.erase(it);
					}
					return unfinished();
				}

				new_board->copy_data(*_board, false, false);
				new_board->_is_active = true;
				new_board->make_move(move, false, true);

				// Repetition draw in quiescence (Qc6+ perpetual fix): captures
				// can never repeat a previous position (material strictly
				// decreases along the path), but quiet checks, evasions and
				// promos can. path_history == nullptr keeps legacy behaviour.
				const bool q_is_rep_draw = (path_history != nullptr && !move.is_capture()
					&& position_is_draw_by_repetition(branch_history, *new_board));

				// position pushed for the duration of the recursion by the PathScope below
				// zobrist key is already computed incrementally by make_move()

				// No TT sharing (same reason as in explore_new_move)
				child = monte_node_buffer.get_first_free_node();

			// Buffer full
			if (child == nullptr) {
				// Saturation plug (bug #1): the scratch board popped above
				// was never attached — give the slot back.
				if (new_board->_buffer_index >= 0 && !monte_board_buffer._bulk_resetting) {
					monte_board_buffer.free_index(new_board->_buffer_index);
				}
				_time_spent += clock() - begin_monte_time;
				QCOUNT(buffer_full);
				if (g_shared_tree && q_claimed) {
					NodeLock lk(this);
					auto it = _children.find(move);
					if (it != _children.end() && it->second._node == nullptr) _children.erase(it);
				}
				return unfinished();
			}

				child->_board = new_board;

				if (g_shared_tree && q_claimed) {
					NodeLock lk(this);
					if (_children[move]._node == nullptr) {
						_children[move]._node = child;
						_children[move]._propagated_nodes = child->_nodes;
						child->_parent_count++;
					}
					else if (_children[move]._node != nullptr) {
						child = _children[move]._node;
					}
					child_link = nullptr;
				}
				else if (g_shared_tree) {
					// Shared NOPLACEHOLDER bisection path (no claim): locked
					// insert-or-adopt, never the unlocked legacy add_child below
					// (unlocked insert races rehash -> map corruption).
					NodeLock lk(this);
					auto it = _children.find(move);
					if (it == _children.end() || it->second._node == nullptr) {
						_children[move]._node = child;
						_children[move]._propagated_nodes = child->_nodes;
						child->_parent_count++;
					}
					else {
						child = it->second._node;
					}
					child_link = nullptr;
				}
				else {
					add_child(child, move);
					child_link = &_children[move];
				}

				// Score the repetition draw here (not in the recursion): the
				// fresh node becomes a draw leaf mirroring explore_new_move,
				// so the recursion below returns 0 via the terminal fast path.
				// An adopted shared node (child->_board != new_board) is never
				// touched: the draw is path-local, the node is not.
				if (q_is_rep_draw && child != nullptr && child->_board == new_board) {
					init_terminal_draw_child(child, new_board, eval, network);
				}
			}

			// Recursive call on the child - #7/B-1: pushes the child position for
			// the duration of the recursion, pop guaranteed on scope exit.
			int score;
			{
				PathScope _ps(branch_history, *child->_board);
				score = score_from_child(-child->quiescence(board_buffer, eval, new_depth - 1, search_alpha, search_beta, -bound_to_child(beta), -bound_to_child(alpha), network, false, beta_margin, &branch_history));
			}
			// Aborted below: score is a partial bound. Never cut, store or propagate it.
			if (g_search_abort) {
				_time_spent += clock() - begin_monte_time;
				QCOUNT(abort);
				return alpha;
			}
			// A quiet move to a terminal draw is a repetition of this path (or, rarely,
			// a stalemate): either way the score is not stored as a value of the position.
			if (child->_is_terminal && child->_deep_evaluation._value == 0 && !move.is_capture())
				g_q_path_draws++;
			int previous_child_nodes = 0;
			if (g_shared_tree) {
				NodeLock lk(this);
				auto it = _children.find(move);
				if (it != _children.end() && it->second._node != nullptr)
					previous_child_nodes = it->second._propagated_nodes;
			}
			else if (child_link != nullptr) {
				previous_child_nodes = child_link->_propagated_nodes;
			}
			_nodes += child->_nodes - previous_child_nodes;
			if (g_shared_tree) {
				NodeLock lk(this);
				if (_children.contains(move) && _children[move]._node != nullptr)
					_children[move]._propagated_nodes = child->_nodes;
			}
			else if (child_link != nullptr) {
				child_link->_propagated_nodes = child->_nodes;
			}

		// Beta cut-off
		if (score >= beta) {
			// Fail-high: propagate the cutting child's searched evaluation BEFORE
			// returning, so the parent never reads a stale static value here.
			_deep_evaluation = evaluation_from_child(child->_deep_evaluation, _board->_player);
			if (g_q_path_draws == q_path_draws_at_entry)
				transposition_table.store(_board->_zobrist_key, score, depth, TT_BETA, _deep_evaluation.uncertainty_byte()); // #5: store actual score, not beta
			_time_spent += clock() - begin_monte_time;
			QCOUNT(beta2);
			return score;
		}

			if (score > best_score) {
				best_score = score;
				best_scored_move = move;
			}

			// Raise alpha if the static evaluation is higher
			if (score > alpha) {
				alpha = score;
			}
		}
	}

	// Update the board evaluation with the best move (once, after all explored moves)
	// Guard: only if at least one move was explored THIS call. On a repeat visit
	// where every move got pruned (delta/depth), _children may still hold stale
	// entries from a previous visit of this pooled node; propagating them would
	// overwrite the fresh stand-pat evaluation (regression from NPS Opt #16).
	if (move_index > 0) {
		Move best_move;

		if (g_search_value_propagation) {
			NodeLock vlock(this);
			// Negamax hygiene: the propagated evaluation must come from the child
			// with the best SEARCHED VALUE - that is what defines alpha. Ranking
			// candidates by get_node_score (WDL/softmax-flavoured, used for move
			// choice) instead copied whatever child happened to rank first there,
			// which decouples from value exactly in tactical positions: quiescence
			// returned +151 here while storing the -395 of a differently-ranked
			// sibling, freezing verdicts at garbage.
			int side_sign = _board->get_color();
			long long best_value = LLONG_MIN;
			for (auto const& [move, child_link] : _children) {
				if (!child_link._node) continue;
				const long long v = child_link._node->_deep_evaluation._value * side_sign;
				if (v > best_value || (v == best_value && move == best_scored_move)) {
					best_value = v;
					best_move = move;
				}
			}

			bool all_moves_explored = children_count() == _board->_got_moves;
			if (!all_moves_explored && !best_move.is_null_move()
				&& _deep_evaluation._value * side_sign >= value_from_child((int)best_value * side_sign, _board->_player) * side_sign) {
				best_move = Move(); // stand pat wins on value
			}
		}
		else {
			bool all_moves_explored = children_count() == _board->_got_moves;
			best_move = get_best_score_move(search_alpha, search_beta, !all_moves_explored);
		}

		if (!best_move.is_null_move()) {
			if (g_shared_tree) {
				NodeLock lk(this);
				auto it = _children.find(best_move);
				if (it != _children.end() && it->second._node != nullptr)
					_deep_evaluation = evaluation_from_child(it->second._node->_deep_evaluation, _board->_player);
			}
			else {
				_deep_evaluation = evaluation_from_child(_children[best_move]._node->_deep_evaluation, _board->_player);
			}
		}
	}

	// TT Store
	// BUGFIXES #4: if the final value is the stand-pat floor (no child beat it, so
	// alpha == stand_pat while alpha > original_alpha), it is NOT an exact searched
	// value but a static lower bound. Marking it TT_STANDPAT (consumed like
	// TT_BETA) instead of TT_EXACT avoids window-independent false cutoffs
	// (this unblocked #11 plan A). On the rare exact tie
	// child==stand_pat, TT_EXACT degrades to TT_STANDPAT: conservative, so sound.
	const int result = alpha > original_alpha || best_score == -INT32_MAX ? alpha : best_score;
	TTFlag tt_flag;
	if (alpha <= original_alpha)
		tt_flag = TT_ALPHA;
	else if (alpha == stand_pat)
		tt_flag = TT_STANDPAT;
	else
		tt_flag = TT_EXACT;
	// A value that depends on a path-local repetition draw below is not a value of
	// the position: storing it would hand the draw to every transposition.
	if (g_q_path_draws == q_path_draws_at_entry)
		transposition_table.store(_board->_zobrist_key, result, depth, tt_flag, _deep_evaluation.uncertainty_byte());

	// Computation time
	_time_spent += clock() - begin_monte_time;

	QCOUNT(normal);
	return result;
}

// Returns the number of fully explored child nodes
int Node::get_fully_explored_children_count() const {
	int count = 0;

	NodeLock lk(this);
	for (auto const& [_, child_link] : _children) {
		if (child_link._node != nullptr && child_link._node->_fully_explored) {
			count++;
		}
	}

	return count;
}

// Returns the sum of the children node counts.
// DAG-safe and iterative: link-on-create joins transpositions into a graph
// that can loop back (A->B->A via different paths, invisible to path-local
// repetition guards). A global visited set counts each distinct node once:
// linear O(V+E), terminates on cycles, no recursion depth risk.
// (The naive recursion exhausted the 16MB stack on cyclic graphs:
// STATUS_STACK_OVERFLOW; a path-local ancestor set fixed the crash but
// re-walks shared subtrees per path -> exponential on highly-shared DAGs,
// e.g. pawn-endgame transpositions hanging get_total_nodes.)
// Note: shared nodes are counted once, not once per parent edge (the old
// multi-count inflated totals under DAG sharing). Identical on trees.
int Node::count_children_nodes() const {
	std::unordered_set<const Node*> visited;
	visited.insert(this);
	std::vector<const Node*> stack;
	stack.reserve(1024);
	for (auto& [move, child_link] : _children) {
		const Node* child = child_link._node;
		if (child == nullptr) continue;
		if (visited.insert(child).second) stack.push_back(child);
	}
	int sum = 0;
	while (!stack.empty()) {
		const Node* node = stack.back();
		stack.pop_back();
		++sum;
		for (auto& [m2, cl2] : node->_children) {
			const Node* c2 = cl2._node;
			if (c2 == nullptr) continue;
			if (visited.insert(c2).second) stack.push_back(c2);
		}
	}
	return sum;
}

// Returns the total node count
// TODO: should only be used to tell whether the buffer is full
int Node::get_total_nodes() const {
	return count_children_nodes() + 1;
}

// Evaluates the position
void Node::evaluate_position(Evaluator* evaluator, bool display, Network * network, bool game_over_check, bool static_only) {
	_board->evaluate(&_static_evaluation, evaluator, display, network, game_over_check);

	if (!static_only) {
		_deep_evaluation = _static_evaluation;
	}
}

// Quiet one-square push by a passed pawn (no enemy pawn in front
// ahead, file + adjacent files): cheap heuristic (reads _array, no
// pawn structure) to spot moves that create a threat of
// promotion. Serves the passed-pawn prior of the selection (pick_random_child).
static bool is_passed_push(const Board* b, const Move& move) {
	if (move.is_capture() || move.is_promotion()) return false;
	const bool white = b->_player;
	if (b->_array[move.start_row][move.start_col] != (white ? w_pawn : b_pawn)) return false;
	if (move.end_col != move.start_col) return false;
	const int8_t dir = white ? 1 : -1;
	if (move.end_row != move.start_row + dir) return false;
	if (b->_array[move.end_row][move.end_col] != none) return false;
	const uint8_t en = static_cast<uint8_t>(white ? b_pawn : w_pawn);
	// Cases DEVANT, apres la poussee (end_row + dir) : la case de depart
	// contient encore le pion lui-meme, il faut partir d'au-dela.
	int k = (int)move.end_row + dir;
	while (white ? (k <= 7) : (k >= 0)) {
		if (b->_array[k][move.end_col] == en) return false;
		if (move.end_col > 0 && b->_array[k][move.end_col - 1] == en) return false;
		if (move.end_col < 7 && b->_array[k][move.end_col + 1] == en) return false;
		k += dir;
	}
	return true;
}

// Share of the visits of a node that goes to the child giving it its value
static constexpr double VALUE_CHILD_SHARE = 0.5;

// Returns a pseudo-random child node, weighted by evaluations and node counts
Move Node::pick_random_child(const double alpha, const double beta, const double gamma, const DagExcl* dag_excl, const PositionHistory* path) {
	// Positions where every move wins and the search wastes time separating them:
	//   8/8/8/1r5p/2p4k/2Kb4/8/8 b - - 1 69
	// r2qr1k1/3bbp1p/p2pn1p1/3QP3/3P4/3B1N2/1P1B1PPP/R3R1K1 w - - 1 24 : pareil
	//   3b2rk/3P2pp/8/p7/8/2Q1p3/PP1p1pPP/3RqR1K b - - 1 36 (should not spend 100% on one move)
	// 8/8/8/1r5p/2p2k2/2Kb4/8/8 b - - 5 71 : pareil...
	//   R3r1k1/1P3p2/3p2p1/5nb1/4r3/2P1p2P/4N3/2BK4 w - - 2 36 (Rc8 deserves a look)
	// r1r3k1/pp2bppp/3q4/3Pnp2/4nB2/2NB4/PP3PPP/R2QR1K1 w - - 5 16 : ???

	// Phase 6: serialize _children iteration/insertion under the shared tree.
	NodeLock lk(this);

	// Best explorable move
	Move move_to_play = Move();
	double explorable_best_score = -DBL_MAX;

	// Move scores

	int color = _board->get_color();

	// Best evaluation value
	int max_eval = -INT_MAX;

	// Best winning chance
	double max_avg_score = 0.0;

	// Child giving its value to this node
	Move best_value_move = Move();
	Node* best_value_child = nullptr;
	bool value_tied = false;

	for (auto const& [move, child_link] : _children) {
		Node* child = child_link._node;
		if (child == nullptr) continue; // shared-tree claim placeholder
		// A child repeating a position of the search path is a draw for this path
		const Evaluation* rep_eval = path_child_eval(path, child);
		const Evaluation& e = rep_eval != nullptr ? *rep_eval : child->_deep_evaluation;
		if (e._value * color == max_eval) value_tied = true;
		if (e._value * color > max_eval) {
			value_tied = false;
			max_eval = e._value * color;
			best_value_move = move;
			best_value_child = child;
		}

		if (_board->_player ? e._avg_score > max_avg_score : 1 - e._avg_score > max_avg_score) {
			max_avg_score = _board->_player ? e._avg_score : 1 - e._avg_score;
		}
	}

	// The value of this node is the one of that child: half of the visits check it, the scores below
	// share the others. Without this rule a node of 9134 visits kept the value of a reply searched 166
	// times, whose refutation had 2 visits (docs/FINE70-CLOCK-2912.md, section 4). Tied values rest on
	// no child in particular: the scores decide.
	if (dag_excl == nullptr && best_value_child != nullptr && !value_tied && best_value_child->_can_explore
		&& best_value_child->_iterations < VALUE_CHILD_SHARE * _iterations
		&& !(path != nullptr && position_is_draw_by_repetition(*path, *best_value_child->_board))) {
		_children[best_value_move]._chosen_iterations++;
		return best_value_move;
	}

	MoveScoreList move_scores = get_move_scores(alpha, beta, false, -100, max_eval, max_avg_score, path);

	struct ScoredMove {
		Move move;
		double score;
	};

	// Boost each move value according to its rank
	static constexpr double boost_table[5] = { 25.0, 8.0, 4.0, 3.0,	2.0 };

	ScoredMove top[5];
	int top_count = 0;

	// Insertion into a bounded top-5, descending by score.
	// The former decrement-without-shift version corrupted the ranking whenever
	// an incoming score had to travel more than one slot once the list was full
	// (elements were overwritten instead of shifted down).
	for (auto const& [move, score] : move_scores) {

		// Worse than (or equal to) the current 5th, list already full: reject
		if (top_count == 5 && score <= top[4].score) {
			continue;
		}

		// Insertion rank among the current entries
		int pos = 0;
		while (pos < top_count && top[pos].score >= score) {
			pos++;
		}

		if (pos >= 5) {
			continue;
		}

		// Shift the tail down, dropping the old 5th when the list is full
		const int last = min(top_count, 4);
		for (int k = last; k > pos; --k) {
			top[k] = top[k - 1];
		}
		top[pos] = { move, score };

		if (top_count < 5) {
			top_count++;
		}
	}

	// Apply the bonus. OPTI_TIE_RANK: tied scores share the bonus of their rank
	// (rank = number of top scores strictly above), instead of ranks taken from
	// the hash order of _children (equal-valued transpositions are common in a DAG)
	static const bool tie_rank = getenv("OPTI_TIE_RANK") != nullptr;
	if (tie_rank) {
		for (auto& [move, score] : move_scores) {
			int r = 0;
			while (r < top_count && top[r].score > score) r++;
			if (r < top_count) score *= boost_table[r];
		}
	}
	else for (int i = 0; i < top_count; ++i) {
		Move m = top[i].move;
		move_scores[m] = top[i].score * boost_table[i];
	}

	// Passed-pawn prior: passed pawn pushes (is_passed_push, defined
	// earlier in this file) get a guaranteed share of exploration,
	// decreasing with visits (like the trust prior) so as not to
	// lock in afterwards. Without it, a line like ...c2 (first
	// impression -2600 via g8=Q+ in quiescence) only gets crumbs and
	// is never validated. Selection only (the PV via get_best_score_move
	// is intact). OFF by default (OPTI_PRIOR_PASSER), calibrated on probes.
	static const double passer_prior = [] {
		const char* e = getenv("OPTI_PRIOR_PASSER");
		return e ? atof(e) : 5.0;
	}();
	if (passer_prior > 0.0) {
		for (auto& [move, score] : move_scores) {
			if (!is_passed_push(_board, move)) continue;
			int visits = 0;
			auto it = _children.find(move);
			if (it != _children.end() && it->second._node != nullptr) {
				visits = max(it->second._chosen_iterations, it->second._node->_iterations);
				if (visits < 0) visits = 0;
			}
			score *= 1.0 + passer_prior / (1.0 + (double)visits);
		}
	}

	// TD-010 saturation guard: when arenas are capped, refinement-only
	// search freezes onto the early leader (measured FEN1: f5/+246
	// bit-identical over 52k iters, 69% visits, ~20 moves <=16 visits).
	// Cause: softmax underflow crushes early-negative children to ~1e-100,
	// so score = move_score * exploration can never recover them, and the
	// top-5 x25 boost locks the leader. Floor crushed scores at a fraction
	// of the best move_score so the exploration term can schedule every
	// expanded child again. Gated on saturation: roomy searches bind a
	// zero floor (bit-identical behaviour while expansion is possible).
	static const double score_floor_frac = [] {
		const char* e = getenv("OPTI_SCORE_FLOOR");
		return e ? atof(e) : 0.01;
	}();
	double score_floor = 0.0;
	if (score_floor_frac > 0.0 && (monte_board_buffer.is_full() || monte_node_buffer.is_full())) {
		double m = 0.0;
		for (auto const& [_, s] : move_scores) m = max(m, s);
		score_floor = m * score_floor_frac;
	}

	Move best_move;
	double best_score = 0.0;

	// Gamma (hoisted out of loop - depends only on parent state)
	const double new_gamma = gamma / (1.0 - _static_evaluation._uncertainty / 2.0) / (1.0 - _board->_adv / 2.0);

	// Look at every move
	for (auto const& [move, child_link] : _children) {
		// Bug 1 opt 3 - edge section-3 excluded on this path: kept out of best_move
		// AND move_to_play, so the remaining iterations of this grogros_zero call
		// no longer spin on it. OFF: dag_excl == nullptr -> no effect ->
		// byte-identical to the tree.
		if (dag_excl != nullptr && dag_excl->contains(move)) continue;
		Node* child = child_link._node;
		if (child == nullptr) continue; // shared-tree claim placeholder

		// Move score
		double move_score = move_scores[move];

		// Exploration factor (virtual loss: descents in progress
		// count as visits to spread the Lazy SMP threads;
		// explicit loads: no arithmetic on atomic)
		const int vl_visits = child_link._chosen_iterations.load(std::memory_order_relaxed)
			+ child_link._inflight.load(std::memory_order_relaxed) * g_virtual_loss;
		int child_iterations = max(vl_visits, (int)child->_iterations.load(std::memory_order_relaxed));

		// Exploration score
		double exploration_score = child_iterations == 0 ? _iterations * 2 : exp(new_gamma * log((double)_iterations / (double)child_iterations));

		// Final score
		double score = move_score * exploration_score;

		// rnbqkbnr/pppp1ppp/8/4p3/6P1/5P2/PPPPP2P/RNBQKBNR b KQkq - 0 2: Qh4 should stay at 99% chosen while the others are still examined normally

		// If not every move has been examined, raise the score sharply
		//if (child->get_fully_explored_children_count() < child->_board->_got_moves) {
		//	score *= 10.0;
		//}

		// r2qk2r/1pp1b3/p3p3/n2P1bp1/4N2p/P3QP1B/1P6/2KR3R w kq - 1 21: needs fixing
		// R3r1k1/1P3p2/3p2p1/5nb1/4r3/2P1p2P/4N3/2BK4 w - - 2 36 : Tc8...

		// Apply a bonus while some moves are still unexamined
		// Phase 6: skipped under the shared tree (iterates the CHILD's map =
		// nested locking; DAG cycles could deadlock — see NodeLock protocol).
		if (!g_shared_tree && child->_is_stand_pat_eval && path_child_eval(path, child) == nullptr) {
			Evaluation best_eval = Evaluation();
			//Evaluation best_eval = child->_deep_evaluation;

			for (auto const& [move2, child_link2] : child->_children) {
				if (child_link2._node == nullptr) continue;
				if (child->_board->_player ? (child_link2._node->_deep_evaluation > best_eval) : (child_link2._node->_deep_evaluation < best_eval)) {
					best_eval = child_link2._node->_deep_evaluation;
				}
			}

			// FIXME *** what to do if there no fully explored move?
			// FIXME *** should we just change the overall score to the potential eval we are getting here instead of a multiplier?

			//const float multiplier = best_eval._evaluated ? 1.0f + abs(best_eval._value - child->_deep_evaluation._value) / 0.000001f : 1.0f;

			//cout << "move: " << _board->move_label(move) << " | move_score: " << score << " | moves explored " << child->get_fully_explored_children_count() << "/" << (int)child->_board->_got_moves << " = score : " << score << " | stand pat : " << child->_deep_evaluation._value << " | best eval : " << (best_eval._evaluated ? to_string(best_eval._value) : "N/A") << " | multiplier : " << multiplier << endl;
			//cout << "move: " << _board->move_label(move) << " | move_score: " << score << " | stand pat : " << child->_deep_evaluation._value << " | best eval : " << (best_eval._evaluated ? to_string(best_eval._value) : "N/A") << endl;
			//score *= 10.0;
			//score *= multiplier;

			if (best_eval._evaluated) {
				best_eval = evaluation_from_child(best_eval, child->_board->_player);
				if (best_eval._value * color > max_eval) {
					max_eval = best_eval._value * color;
				}

				if (_board->_player ? best_eval._avg_score > max_avg_score : 1 - best_eval._avg_score > max_avg_score) {
					max_avg_score = _board->_player ? best_eval._avg_score : 1 - best_eval._avg_score;
				}

				score = get_node_score(alpha, beta, max_eval, max_avg_score, _board->_player, &best_eval) * exploration_score;
				//cout << "new score: " << score << endl;
			}
		}
		// TD-010 floor (computed above, 0.0 unless capped): a crushed
		// move_score must stay schedulable via the exploration term.
		// Applied to the final score so the stand-pat re-rank path above
		// is covered identically.
		const double floored_score = score_floor * exploration_score;
		if (score < floored_score) score = floored_score;
		// Use the evaluation gap between the moves and the stand pat?

		//cout << "move: " << _board->move_label(move) << " | move_score: " << move_score << " | exploration_score : " << exploration_score << " | fully_explored : " << child->get_fully_explored_children_count() << " / " << child->children_count() << " = score : " << score << endl;

		// If the score is better
		if (score > best_score) {
			best_score = score;
			best_move = move;
		}

		// If the move is explorable (a child repeating a position of the path
		// is a draw leaf for this path: descending it would learn nothing)
		if (child->_can_explore && score > explorable_best_score
			&& !(path != nullptr && position_is_draw_by_repetition(*path, *child->_board))) {
			explorable_best_score = score;
			move_to_play = move;
		}
	}

	//cout << "best move: " << _board->move_label(best_move) << " | best score: " << best_score << endl << endl;

	// Bug 1 opt 3 - every explorable edge section-3 excluded on this path: no
	// candidate. Report "nothing" (null move); explore_random_child counts the
	// iteration and returns without spinning or touching _children[null].
	// OFF: dag_excl == nullptr -> this case never occurs, the tree path
	// strictement inchange.
	if (best_move.is_null_move()) {
		if (dag_excl != nullptr) return Move();
		if constexpr (dag_debug)
			cout << "null move considered to be the best??" << endl;
	}

	// Credit the branch that will actually be refined (true UCT visit counting).
	// The former version credited best_move even when the descent went to
	// move_to_play: whenever a non-explorable child (terminal/draw leaf) topped
	// the ranking, it absorbed every visit while OTHER branches were being
	// refined, so get_most_explored_child_move() - which selects the played
	// move - locked onto it regardless of what the search actually learned.
	if (move_to_play.is_null_move()) {
		if (!best_move.is_null_move()) {
			if (_children.contains(best_move)) _children[best_move]._chosen_iterations++;
		}
		return best_move;
	}

	if (move_to_play.is_null_move()) {
		if (!best_move.is_null_move()) {
			if (_children.contains(best_move)) _children[best_move]._chosen_iterations++;
		}
		return best_move;
	}

	// The key always exists here (move_to_play came from iterating _children);
	// avoid at()'s throw and any iterator const-quirks entirely.
	if (_children.contains(move_to_play)) {
		_children[move_to_play]._chosen_iterations++;
		return move_to_play;
	}
	if (!best_move.is_null_move()) {
		if (_children.contains(best_move)) _children[best_move]._chosen_iterations++;
	}
	return best_move;
}

// Returns the move scores
MoveScoreList Node::get_move_scores(const double alpha, const double beta, const bool consider_standpat, const int qdepth, int precomputed_max_eval, double precomputed_max_avg_score, const PositionHistory* path) const {

	// The stand pat is associated with the null move

	// TEST: 8/8/8/1r5p/2p2k2/2Kb4/8/8 b - - 5 71

	int color = _board->get_color();

	// Best evaluation value
	int max_eval = precomputed_max_eval != INT_MIN ? precomputed_max_eval : -INT_MAX;

	// Best winning chance
	double max_avg_score = precomputed_max_eval != INT_MIN ? precomputed_max_avg_score : 0.0;

	// Find the best evaluation and the best score among all possible moves
	if (precomputed_max_eval == INT_MIN) {
	for (auto const& [_, child_link] : _children) {
		Node* child = child_link._node;
		if (child == nullptr) continue; // shared-tree claim placeholder
		const Evaluation* rep_eval = path_child_eval(path, child);
		const Evaluation& e = rep_eval != nullptr ? *rep_eval : child->_deep_evaluation;
		if (e._value * color > max_eval) {
				max_eval = e._value * color;
			}

			if (_board->_player ? e._avg_score > max_avg_score : 1 - e._avg_score > max_avg_score) {
				max_avg_score = _board->_player ? e._avg_score : 1 - e._avg_score;
			}
		}
	}

	if (consider_standpat) {
		// If the stand pat beats the best move
		if (_deep_evaluation._value * color > max_eval) {
			max_eval = _deep_evaluation._value * color;
		}
		if (_board->_player ? _deep_evaluation._avg_score > max_avg_score : 1 - _deep_evaluation._avg_score > max_avg_score) {
			max_avg_score = _board->_player ? _deep_evaluation._avg_score : 1 - _deep_evaluation._avg_score;
		}
	}

	MoveScoreList move_scores;

	// Stand pat value
	if (consider_standpat) {
		move_scores.emplace(Move(), get_node_score(alpha, beta, max_eval, max_avg_score, _board->_player));
	}

	// Look at every move
	for (auto const& [move, child_link] : _children) {
		Node* child = child_link._node;
		if (child == nullptr) continue; // shared-tree claim placeholder (caller holds the node lock)
		if (qdepth != -100 && child->_quiescence_depth != qdepth) {
			continue;
		}

		// Laplace-style prior on the WDL verdict of under-refined subtrees.
		// A child whose short-term evaluation is bad (e.g. a sacrifice that only
		// pays off several QUIET plies deeper) would otherwise see its avg_score
		// crater immediately and never be scheduled again, freezing its subtree
		// at its creation-time quiescence value forever. Blending avg_score
		// toward neutral with a strength that decays as the subtree earns visits
		// lets exploration - not a single early verdict - decide which lines get
		// proven. The trust scale tracks the size of the current search so the
		// prior stays meaningful at every budget.
		// v2 REJECTED (367 vs 403, chi2=16.6 signif. regression): also blending
		// _value toward static makes scheduling follow static eval until ~4000
		// visits, neutering search feedback. Avg-only blend kept (neutral).
		Evaluation child_eval;
		const int child_visits = max(child_link._chosen_iterations, child->_iterations);
		constexpr int TRUST_SCALE = 4096;
		// A child repeating a position of the search path is a draw for this path
		const Evaluation* rep_eval = path_child_eval(path, child);
		if (g_search_trust_prior && child_visits < TRUST_SCALE) {
			child_eval = rep_eval != nullptr ? *rep_eval : deep_snapshot(child);
			const float weight = (float)TRUST_SCALE / (float)(TRUST_SCALE + child_visits);
			// Symmetric Laplace blend toward neutral: an under-refined subtree's
			// short-term WDL verdict is unreliable in BOTH directions, so defer
			// judgement until it has earned visits. Verdicts harden quickly
			// (shallow mates stay sharp) yet sacrificial lines remain schedulable.
			const float weight_inv = 1.0f - weight;
			child_eval._avg_score = child_eval._avg_score * weight_inv + 0.5f * weight;
			move_scores.emplace(move, child->get_node_score(alpha, beta, max_eval, max_avg_score, _board->_player, &child_eval));
		}
		else if (rep_eval != nullptr) {
			child_eval = *rep_eval;
			move_scores.emplace(move, child->get_node_score(alpha, beta, max_eval, max_avg_score, _board->_player, &child_eval));
		}
		else {
			move_scores.emplace(move, child->get_node_score(alpha, beta, max_eval, max_avg_score, _board->_player));
		}
	}

	return move_scores;
}

// Returns the node value
double Node::get_node_score(const double alpha, const double beta, const int max_eval, const double max_avg_score, const bool player, Evaluation *custom_eval) const {

	const double min_constant = 1E-100;
	//const double add_constant = 0.05f;
	//const double add_constant = 5.0E-5;
	const double add_constant = 0.000f;
	//const double pure_win_chance_adding = 0.001f; // Bonus for pure winning chances
	const double pure_win_chance_adding = 0.00025f; // Bonus for pure winning chances

	int color = player ? 1 : -1;

	// Evaluation to use
	Evaluation eval = custom_eval != nullptr ? *custom_eval : deep_snapshot(this);

	// Factor 1: evaluation
	double eval_score = eval._value * color;
	//int is_eval_mate = _board->is_eval_mate(_deep_evaluation._value) * color;
	
	//eval_score = (is_eval_mate == 0 ? exp(alpha * (eval_score - max_eval)) : 1.0f / (float)is_eval_mate) + min_constant;
	eval_score = exp(alpha * (eval_score - max_eval)) + min_constant;

	// Factor 2: average score
	const double avg_score = player ? eval._avg_score : 1 - eval._avg_score;
	// Suppression cap on the avg-score softmax: without it a move whose
	// short-term WDL craters (e.g. a sacrifice that only pays off several
	// quiet plies deeper) gets exp(-beta*...) ~ 1e-17 relative weight, which
	// no UCT exploration bonus can ever overcome -> the line is mathematically
	// dead and its subtree never refined. The cap bounds the suppression at
	// exp(-AVG_TERM_CAP) so unproven lines stay schedulable while proven bad
	// ones are still strongly discouraged.
	constexpr double AVG_TERM_CAP = 12.0;
	const double avg_term = -beta * (1 - avg_score) / max(1 - max_avg_score + min_constant, g_avg_norm_floor) * max_avg_score / (avg_score + min_constant);
	const double capped = g_search_avg_cap ? max(avg_term, -AVG_TERM_CAP) : avg_term;
	const double score_score = exp(capped) + min_constant;

	// Bonus for pure winning chances? Positions to check:
	//   R4Q2/6pk/1q6/8/3P4/2N3r1/1K6/8 w - - 5 49 (should find Ra2)
	//   8/6pk/7p/8/4p2P/1R1r2P1/5PK1/8 w - - 5 33 (Rxd3 wins)
	//const float k_avg_score = 0.25f;
	const float k_avg_score = 0.25f;

	const double win_adding = ((player ? eval._wdl.win_chance : eval._wdl.lose_chance) + k_avg_score * avg_score) * pure_win_chance_adding;
	//const double win_adding = (player ? eval._wdl.win_chance : eval._wdl.lose_chance) * pure_win_chance_adding;
	//cout << "win chance: " << (player ? eval._wdl.win_chance : eval._wdl.lose_chance) << ", win_adding: " << win_adding << endl;

	//cout << "eval: " << eval_score << ", score: " << score_score << endl;

	// Factor 3: near-constant addend? to be tested
	const double adding = (avg_score == 0.0f) ? 0.0f : avg_score / max_avg_score * add_constant;

	// Final score
	const double score = eval_score * score_score + adding + win_adding;
	//double score = eval_score * score_score + adding;

	//score *= (1.0f + win_adding);

	//cout << "Node score: " << score << " | eval: " << eval_score << ", score: " << score_score << ", adding: " << adding << ", win_adding: " << win_adding << endl;

	return score;
}

// Returns the move with the best score
Move Node::get_best_score_move(const double alpha, const double beta, const bool consider_standpat, const int qdepth, const PositionHistory* path, const Move& over_move, const Evaluation* over_eval, bool stored) {

	NodeLock lk(this);

	int color = _board->get_color();

	// Best evaluation value
	int max_eval = -INT_MAX;

	// Best winning chance
	double max_avg_score = 0.0;

	// Find the best evaluation and the best score among all possible moves
	// Per-path substitutions: the descended child's path value, draws for
	// children repeating a position of the path
	auto substitute = [&](const Move& m, Node* child) -> const Evaluation* {
		if (over_eval != nullptr && m == over_move) return over_eval;
		return stored ? stored_child_eval(path, child) : path_child_eval(path, child);
	};

	for (auto const& [m, child_link] : _children) {
		Node* child = child_link._node;
		if (child == nullptr) continue; // shared-tree claim placeholder
		const Evaluation* sub = substitute(m, child);
		const Evaluation& e = sub != nullptr ? *sub : child->_deep_evaluation;
		if (e._value * color > max_eval) {
			max_eval = e._value * color;
		}

		if (_board->_player ? e._avg_score > max_avg_score : 1 - e._avg_score > max_avg_score) {
			max_avg_score = _board->_player ? e._avg_score : 1 - e._avg_score;
		}
	}

	if (consider_standpat) {
		// If the stand pat beats the best move
		if (_deep_evaluation._value * color > max_eval) {
			max_eval = _deep_evaluation._value * color;
		}
		if (_board->_player ? _deep_evaluation._avg_score > max_avg_score : 1 - _deep_evaluation._avg_score > max_avg_score) {
			max_avg_score = _board->_player ? _deep_evaluation._avg_score : 1 - _deep_evaluation._avg_score;
		}
	}


	// Best move
	Move best_move = Move();
	double best_score = -DBL_MAX;

	if (consider_standpat) {
		const double standpat_score = get_node_score(alpha, beta, max_eval, max_avg_score, _board->_player);
		if (std::isfinite(standpat_score)) {
			best_score = standpat_score;
			best_move = Move();
		}
	}

	for (auto const& [move, child_link] : _children) {
		Node* child = child_link._node;
		if (child == nullptr) continue; // shared-tree claim placeholder
		if (qdepth != -100 && child->_quiescence_depth != qdepth) {
			continue;
		}
		Evaluation sub_eval;
		const Evaluation* sub = substitute(move, child);
		if (sub != nullptr) sub_eval = *sub;
		double score = child->get_node_score(alpha, beta, max_eval, max_avg_score, _board->_player, sub != nullptr ? &sub_eval : nullptr);
		// NaN scores (overflowed softmax terms) must never win: every comparison
		// against NaN is false, which would leave best_move as the null stand-pat
		// key and poison every caller that indexes _children with it.
		if (std::isfinite(score) && (score > best_score || (best_move.is_null_move() && score == best_score))) {
			best_score = score;
			best_move = move;
		}
	}

	//cout << "best move: " << _board->move_label(best_move) << " | best score: " << best_score << endl;

	return best_move;
}

// Minimal quiescence (does not store nodes)
int Node::minimal_quiescence(Evaluator* eval, int depth, double search_alpha, double search_beta, int alpha, int beta, Network* network) {
	// REVIEW: still very basic, it only judges the evaluation

	// Node initialisation
	init_node();

	// Side to move
	int color = _board->get_color();

	// Evaluate the position
	evaluate_position(eval, false, network, true);

	// Stand pat
	int stand_pat = _deep_evaluation._value * color;

	// In check, so that variations do not end on a check
	// REVIEW: is this too much for a deliberately quick look?
	bool in_check = _board->_player_in_check;

	if (depth <= 0 && !in_check) {
		return stand_pat;
	}

	// Beta cut-off
	if (stand_pat >= beta) {
		return beta;
	}

	// Alpha cut-off
	if (stand_pat > alpha) {
		alpha = stand_pat;
	}

	sort_pending_moves();

	// Look at every capture
	for (int i = 0; i < _board->_got_moves; i++) {

		// Move
		const Move move = _board->_moves[i];

		// H3 re-applied (TD-005): captures, checks, promotions, and quiet
		// evasions when in check are explored (king sidesteps and blocks
		// must be searched alongside captures, else legal evasions are missed).
		if (in_check || move.is_capture() || move.is_promotion() || move.is_checkmate()) {

			// Delta pruning, disabled here
			//constexpr int delta = 250;

			//constexpr int piece_values[6] = { 100, 300, 300, 500, 900, 10000 }; // P, N, B, R, Q, K
			//constexpr int promotion_value = 1000;

			//// Quick estimate of what the move can bring
			//const int best_estimation = move.is_promotion() ? promotion_value : move.is_capture() ? piece_values[(_board->_array[move.end_col][move.end_col] - 1) % 6] : 0;

			//if (!move.is_checkmate() && !in_check && stand_pat + best_estimation + delta < alpha) {
			//	// Skip this move
			//	continue;
			//}

			// Take a slot in the buffer
			Board new_board(*_board);
			new_board.make_move(move, false, true);
			Node child(&new_board);

			// Recursive call on the child
			int score = -child.minimal_quiescence(eval, depth - 1, search_alpha, search_beta, -beta, -alpha, network);

			// Beta cut-off
			if (score >= beta) {
				return beta;
			}

			// Raise alpha if the static evaluation is higher
			if (score > alpha) {
				alpha = score;
			}
		}
	}

	return alpha;
}

// Default constructor: allocates nothing, init() is mandatory
NodeBuffer::NodeBuffer() {
	_nodes = nullptr;
	_length = 0;
}

// Size constructor (bytes): allocates immediately
NodeBuffer::NodeBuffer(const size_t size_bytes) {
	init(static_cast<int>(size_bytes / sizeof(Node)), false);
}

// Initialises the allocation of n boards
void NodeBuffer::init(const int length, bool display) {
	if (_init) {
		if (display)
			cout << "node buffer already initialized" << endl;
		return;
	}

	if (display)
		cout << "\ninitializing node buffer..." << endl;

	_length = length;
	_nodes = new Node[_length];

	// Every node knows its index; the free list holds all free indices
	_free_indices.clear();
	_free_indices.reserve(_length);
	for (int i = _length - 1; i >= 0; i--) {
		_nodes[i]._buffer_index = i;
		_nodes[i]._home_nodes = this; // home arena (cross-thread frees route here)
		_nodes[i]._mtx.clear(std::memory_order_relaxed); // pooled atomic_flag starts clear
		_free_indices.push_back(i);
	}

	_init = true;

	if (display) {
		cout << "node buffer initialized" << endl;
		cout << "node size: " << int_to_round_string(sizeof(Node)) << "b" << endl;
		cout << "length: " << int_to_round_string(_length) << endl;
		cout << "approximate buffer size: " << long_int_to_round_string((long long int)_length * sizeof(Node)) << "b\n\n";
	}
}

// Pops a free index - O(1). Empty stack => -1 (buffer full)
int NodeBuffer::get_first_free_index() {
	if (_free_indices.empty())
		return -1;
	const int index = _free_indices.back();
	_free_indices.pop_back();
	return index;
}

// Frees all the memory
void NodeBuffer::remove() {
	g_buffers_full_logged = false;
	delete[] _nodes;
	_nodes = nullptr;
	_init = false;
	_length = 0;
	_iterator = -1;
	_free_indices.clear();
}

// Global buffer reset: rebuilds the free-index stack and returns every slot
// to the state of a freshly initialised buffer.
// #12: do NOT re-sweep _length with reset(false) (each call cleared a
// robin_map => O(capacity) cost). Called between whole searches (tests,
// puzzle runner per puzzle, CLI commands), never inside a search.
bool NodeBuffer::reset() {
	g_buffers_full_logged = false;
	_free_indices.clear();
	_free_indices.reserve(_length);
	for (int i = _length - 1; i >= 0; i--) {
		_free_indices.push_back(i);
		// Every slot is free again: a stale active flag (with its stale
		// children) made Node::reset's cycle collection see a phantom
		// referrer and keep dead nodes (SessionAccumulation leak)
		_nodes[i]._is_active = false;
		// Drop the children's bucket array. robin_map::clear() keeps bucket_count,
		// and the iteration order of _children (so every first-max tie-break over
		// the children) depends on it: a search after reset() then depended on
		// the searches run before it (Fine70ExactDagSolvesLadder passed alone,
		// failed after other tests). An empty map does not allocate, so slots
		// never used cost nothing here.
		if (_nodes[i]._children.bucket_count() != 0)
			robin_map<Move, ChildLink>().swap(_nodes[i]._children);
	}

	return true;
}

// Returns the first available node in the buffer
Node* NodeBuffer::get_first_free_node() {
	const int index = get_first_free_index();
	if (index == -1)
		return nullptr;

	g_node_allocs++;
	Node* node = &_nodes[index];
	node->_is_active = true;
	node->_initialized = false;
	node->_moves_unsorted = false;
	node->_fully_explored = false;
	node->_can_explore = true;
	node->_is_terminal = false;
	node->_proven = 0;
	node->_nodes = 0;
	node->_iterations = 0;
	node->_board = nullptr;
	node->_children.clear();
	// Recycled nodes MUST NOT carry stale search state into the next puzzle:
	// a stale _deep_evaluation + _quiescence_depth makes the explore_new_move
	// overwrite-guard restore ANOTHER POSITION's eval over a fresh quiescence
	// result, and a stale _static_evaluation._evaluated skips evaluation.
	// (Found via repeat-16x same-puzzle flip: Bc7+ -> d1=R -> Bh8.)
	node->_static_evaluation = Evaluation();
	node->_deep_evaluation = Evaluation();
	node->_quiescence_depth = 0;
	node->_parent_count = 0;
	node->_n_parent_refs = 0;
	node->_latest_first_move_explored = -1;
	node->_time_spent = 0;
	node->_is_stand_pat_eval = true;
	node->_has_path_value = false;
	node->_q_path_tainted = false;
	node->_saved_zobrist = 0;
	return node;
}

// DEBUG: prints the buffer state (how many boards are in use)
void NodeBuffer::display_buffer_state() const {
	int used_boards = 0;
	for (int i = 0; i < _length; i++) {
		if (_nodes[i]._is_active)
			used_boards++;
	}
	cout << "Node buffer state: " << used_boards << " / " << _length << " boards used (" << (used_boards * 100.0 / _length) << "%)" << endl;
}

// Buffer for the Monte-Carlo algorithm
thread_local NodeBuffer monte_node_buffer;

// Logs "buffer full" once per saturation session; reset to false as soon
// as a reset/remove frees space.
thread_local bool g_buffers_full_logged = false;
bool g_tt_main_search = false;
bool g_tt_node_dag = false; // #11 Plan B - see exploration.h
thread_local robin_map<uint64_t, Node*> node_map; // Phase 6: per-thread trees
std::mutex g_node_map_mutex; // Phase 6: shared-tree node_map guard
std::atomic<long long> g_dbg_claims{ 0 }; // TEMPORARY (remove after)
int g_virtual_loss = 4; // OPTI_VLOSS=N overrides (parsed in PuzzleRunner::run)
std::recursive_mutex g_serialize_mutex; // TEMPORARY serialization probe (remove after)
