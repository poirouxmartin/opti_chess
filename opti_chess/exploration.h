#pragma once

// GrogrosZero search: declarations (implementation in exploration_diag.cpp).
//  - Node: one position of the search tree/DAG. _board points into the BoardBuffer pool;
//    _children is a robin_map<Move, ChildLink>; selection stats (visits, in-flight) live on the
//    edge (ChildLink), so they stay correct when several parents share a node.
//  - Entry points: Node::grogros_zero (iterations loop), explore_new_move, explore_random_child,
//    pick_random_child, backup_value, quiescence (bounded tactical search).
//  - Nodes come from the thread_local monte_node_buffer (NodeBuffer), Boards from monte_board_buffer
//    (buffer.h). When a pool is full the search refines the existing tree (prune_full_arenas).
//  - Repetition state is path-local: a PositionHistory is threaded through the descent (stack),
//    never stored on a Node; BackupResult carries the value for the path up the recursion.
//  - Values: Evaluation is white-positive, quiescence/alpha-beta/TT are side-to-move.
//  - Globals g_* below are the A/B switches (g_tt_main_search, g_tt_node_dag, g_shared_tree,
//    g_mcts_solver, g_forced_every...). Most are set from OPTI_* environment variables in
//    exploration_diag.cpp: see docs/ENVIRONMENT.md.
// See also: exploration_diag.cpp, graph_game.h (exact DAG values), buffer.h, zobrist.h,
// opti_chess/ALGORITHMS.md, docs/ARCHITECTURE.md.

#include "board.h"
#include "buffer.h"
#include <robin_map.h>
#include <robin_hash.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <vector>

using namespace tsl;
using PositionHistory = RepetitionHistory;

// Forward: home arena of pooled nodes (defined below; set at Buffer::init).
class NodeBuffer;

// ---------------------------------------------------------------------------
// Search feature toggles - self-play A/B testing (defaults = current best).
// Flip per game from the self-play runner to measure non-regression:
//   g_search_value_propagation: value-argmax backup (false = legacy
//     get_best_score_move ranking, pre-audit behaviour)
//   g_search_trust_prior: Laplace blend of under-refined subtrees' WDL
//   g_search_avg_cap: cap the avg-score softmax suppression (AVG_TERM_CAP)
// ---------------------------------------------------------------------------
extern bool g_search_value_propagation;
extern bool g_search_trust_prior;
//   g_qcheck_min_depth: quiescence looks at quiet checks only while the
//     remaining depth is >= this (default 8 = first 3 plies of depth 10;
//     OPTI_QCHECK_MIN_DEPTH, 0 = every depth)
extern int g_qcheck_min_depth;
extern bool g_search_avg_cap;
//   g_mcts_solver: MCTS-Solver (OPTI_SOLVER=1, default off). Game results
//     proven at the leaves propagate up: a move proven winning proves the
//     node, all moves expanded and proven prove a loss or a draw. Proven
//     nodes below the root are no longer explored.
extern bool g_mcts_solver;

// Adaptive quiescence depth: reduce depth for moves that look bad statically.
// Runtime toggle via OPTI_ADAPTIVE env var (default: OFF for baseline comparison).
extern bool g_adaptive_quiescence;

// Selective deepening: reduce depth for later-discovered moves.
// Runtime toggle via OPTI_SELECTIVE env var (default: OFF).
extern bool g_selective_deepening;

// Check extension (audit A4): +N ply on check-giving moves in quiescence.
// Via OPTI_CHECK_EXT (default 0 = off, wired but disabled).
extern int g_check_extension;

// Forced exploration (anti-starvation round-robin): every Nth refinement
// descends into the least-visited child. Via OPTI_FORCED_EVERY (default
// 1<<30 = OFF). GUI key Y/Z cycles OFF/1024/256/64/16 live.
extern int g_forced_every;
// Firing counter (proof the guard acts, shown in GUI + worker exit log).
extern std::atomic<long long> g_forced_fired;

// Phase 6: shared-tree mode (OPTI_SHARED=1 with OPTI_THREADS>1). All workers
// refine ONE tree (main thread's arenas): node locks guard _children,
// atomics carry the counters, TT is sharded-shared. Default OFF.
extern bool g_shared_tree;
// A position already played scores as a draw at its real third occurrence only. Off in games (second
// occurrence, stronger: docs/FINE70-CLOCK-2912.md), on while the GUI analyses without a bot playing.
extern bool g_game_threefold;

// Quiescence exit census dump (OPTI_QSTATS to print).
void dump_qstats();
// Census gate (defined in exploration_diag.cpp).
extern const bool g_qstats_on;
// Shared-tree trace gate (SHARED_TRACE, read once at startup).
extern const bool g_shared_trace;

// Phase 7a component timers (defined in eval_core.cpp).
extern thread_local double g_t_king_safety_s;
extern thread_local double g_t_ks_power_s;
extern thread_local double g_t_ks_maps_s;
extern thread_local double g_t_ks_misc_s;
extern thread_local double g_t_mobility_s;
extern thread_local double g_t_matpos_s;
extern thread_local double g_t_pawns_s;
extern thread_local double g_t_endgame_s;
// King-safety cache census (defined in eval_king.cpp).
extern thread_local long long g_ks_hits;
extern thread_local long long g_ks_miss;
extern thread_local long long g_ks_clears;

// Hard time deadline for budgeted search (PuzzleRunner TIME mode).
// 0 = none. Set (with g_search_abort=false) at puzzle start; quiescence
// samples the clock (throttled 1/1024) and raises g_search_abort past due;
// quiescence + grogros_zero then unwind promptly so overrun stays in ms.
// Return value on abort is alpha (sound fail-soft bound, same as the
// buffer-full early exits).
// Phase 6: atomics shared by all worker threads (set once, sampled hot).
extern std::atomic<clock_t> g_search_deadline;
extern std::atomic<bool> g_search_abort;

class Node;

struct ChildLink {
	Node* _node = nullptr;
	std::atomic<int> _chosen_iterations{ 0 };
	int _propagated_nodes = 0;
	// Virtual loss: descents currently inside this edge (Lazy SMP). Added to
	// the visit count in pick_random_child so sibling threads spread out;
	// RAII-guarded in explore_random_child (net zero on legacy path).
	std::atomic<int> _inflight{ 0 };
	ChildLink() = default;
	// atomic is not copyable: copy by value snapshot (map rehash/insert).
	ChildLink(const ChildLink& o) : _node(o._node), _chosen_iterations(o._chosen_iterations.load(std::memory_order_relaxed)), _propagated_nodes(o._propagated_nodes), _inflight(o._inflight.load(std::memory_order_relaxed)) {}
	ChildLink& operator=(const ChildLink& o) {
		_node = o._node;
		_chosen_iterations.store(o._chosen_iterations.load(std::memory_order_relaxed), std::memory_order_relaxed);
		_propagated_nodes = o._propagated_nodes;
		_inflight.store(o._inflight.load(std::memory_order_relaxed), std::memory_order_relaxed);
		return *this;
	}
};

// #11 Plan B - Bug 1 option 3: per-traversal exclusion (anti-spin, section 3).
// A path-local list living ONLY on the stack of the current grogros_zero
// frame - never stored on a Node/ChildLink (both are SHARED under the DAG,
// cf. invariant 772183a). Fixed size: zero allocation on the hottest path
// (perf #1). On overflow we fall back to the former behaviour (a conservative
// cut) - sound, merely sub-optimal.
struct DagExcl {
	static constexpr int CAP = 24;
	Move moves[CAP];
	int count = 0;
	bool contains(const Move& m) const {
		for (int i = 0; i < count; ++i) if (moves[i] == m) return true;
		return false;
	}
	void add(const Move& m) {
		if (count < CAP && !contains(m)) moves[count++] = m;
	}
};

// #11 repetition under the DAG (graph history interaction). A repetition is
// path-local: a child whose position is already on the current search path
// is scored as a draw FOR THIS PATH, in selection and in the value that goes up
// the recursion in a BackupResult. A shared node stores the best STORED value of
// its children instead, whatever the path: the exact values written by
// refresh_graph_values satisfy that rule at every node, so a descent that learns
// nothing new changes nothing (see backup_value).
struct BackupResult {
	Evaluation value;
	bool set = false;
};

// Arenas full: frees about a quarter of the node arena by collapsing rarely
// visited subtrees (called by the search root). g_pruned_nodes counts them.
class Node;
bool prune_full_arenas(Node* root);
extern thread_local long long g_pruned_nodes;
extern bool g_arena_pruning; // default on, OPTI_NO_PRUNE=1 turns it off

// Stack-allocated move score list replacing robin_map<Move, double>.
// Zero heap allocation; O(n) lookup is fine for ~30 children.
struct MoveScoreList {
	struct Entry {
		Move move;
		double score;
	};
	static constexpr int CAP = max_moves;
	Entry entries[CAP];
	int count = 0;

	void emplace(const Move& m, double s) {
		if (count < CAP) entries[count++] = { m, s };
	}

	double& operator[](const Move& m) {
		for (int i = 0; i < count; ++i)
			if (entries[i].move == m) return entries[i].score;
		static double fallback = 0.0;
		return fallback;
	}

	const Entry* begin() const { return entries; }
	const Entry* end() const { return entries + count; }
	Entry* begin() { return entries; }
	Entry* end() { return entries + count; }
};

// TODO:
// Instead of holding a board, store only the index of the board in the buffer?

// Node of the exploration tree.
//
// Important for repetitions and future transpositions:
// - the node stores the "positional" state of the exploration (evaluations, children, counters),
// - the history of repeated positions deliberately stays outside the node and is passed
//   through the call stack, because it depends on the current path and not on the position alone.
class Node {
public:

	// Variables

	// Board: FIXME -> index of the board in the buffer?
	Board* _board = nullptr;

	// Move played to reach this board (FIXME: is it already stored in the board?)
	//Move _move;

	// Children with their associated move.
	// Selection statistics and propagated node counters live on the edge, so they stay
	// correct when several parents share the same node.
	robin_map<Move, ChildLink> _children;

	// Phase 6: per-node spinlock guarding _children mutation + iteration under
	// the shared tree (expand claim/publish, pick/score iteration). Only used
	// when g_shared_tree is set; legacy path never touches it (zero cost).
	// Cleared in get_first_free_node + NodeBuffer::init (pooled storage).
	std::atomic_flag _mtx;
	void lock_node() {
		while (_mtx.test_and_set(std::memory_order_acquire)) {
			// brief holds: plain spin (no pause intrinsic to avoid headers)
		}
	}
	void unlock_node() { _mtx.clear(std::memory_order_release); }

	// Children
	//vector<Node*> _children;

	// To speed up the search for the first unexplored move
	int _latest_first_move_explored = -1;

	// Number of nodes in the current subtree.
	// This counter is tree-local: it is only correct as long as a node is not shared
	// between several parents.
	// Phase 6: atomic (shared-tree concurrent adds; stats/TT-depth only).
	std::atomic<int> _nodes{ 0 };
	//int _nodes = count_children_nodes() + 1;

	// Number of explorations by the GrogrosZero algorithm
	// Phase 6: atomic (fetch_add) under shared tree; plain ops stay valid.
	std::atomic<int> _iterations{ 0 };

	// Number of parents referencing this node.
	int _parent_count = 0;

	// Parent slots: never filled any more (no writer since OPTI_DAG_PROPAGATE was removed).
	// Still reset on recycle and read by the cli diagnostics.
	static constexpr int max_parent_refs = 4;
	Node* _parent_refs[max_parent_refs] = {};
	Move _parent_moves[max_parent_refs];
	uint8_t _n_parent_refs = 0;

	// TODO: several node types are needed: quiet nodes (the ones searched by GrogrosZero), quiescence nodes, transposition nodes...
	// The research_nodes will be used for Grogros's thinking time, arrow drawing and so on...

	// Computation time
	clock_t _time_spent = 0;

	// Depth of the quiescence search
	int _quiescence_depth = 0;

	// Has this node been explored completely?
	bool _fully_explored = false;

	// Is there anything left to explore?
	bool _can_explore = true;

	// Static evaluation of the position
	Evaluation _static_evaluation;

	// Evaluation of the position after search
	Evaluation _deep_evaluation;

	// Is this a terminal node?
	bool _is_terminal = false;

	// Proven game result (MCTS-Solver, path-independent): 0 unknown, 1 white
	// wins, -1 black wins, 2 draw. Set at game-over leaves; propagated up
	// only when g_mcts_solver is on.
	int8_t _proven = 0;

	// Node initialized?
	bool _initialized = false;

	// Moves generated by init_node but not flagged nor sorted yet: call sort_pending_moves()
	// before reading _board->_moves
	bool _moves_unsorted = false;

	// The evaluation value is the stand pat
	bool _is_stand_pat_eval = true;

	// #11 repetition: last value of this node that differed from the stored one
	// because of the path (a repetition scored as a draw), computed with the set
	// of path positions hashed in _path_sig. Reused only for that same set
	// (see path_child_eval / BackupResult).
	bool _has_path_value = false;
	// The leaf quiescence of this node met a repetition draw of its path (scored
	// for that path only): the node is never published in node_map nor written to
	// the main-search TT. Ancestors are not tainted (that killed the DAG sharing
	// Fine #70 needs). Sticky until the node is recycled.
	bool _q_path_tainted = false;
	uint64_t _path_sig = 0;
	Evaluation _path_value;

	// Whether it is active in the buffer
	bool _is_active = false;

	// Index in monte_node_buffer (-1 = object outside the buffer: do not recycle)
	int _buffer_index = -1;

	// Home arena that owns this slot (nullptr = outside any buffer).
	// Cross-thread frees (GUI worker builds, main thread recycles) route here.
	NodeBuffer* _home_nodes = nullptr;

	// Zobrist key snapshot taken before Node::reset() zeroes the board.
	// Used by recycle_detached_node to erase the correct node_map entry
	// even after reset_board() has cleared _board->_zobrist_key.
	uint64_t _saved_zobrist = 0;

	// Index of this node in the last graph refresh, valid when _graph_epoch is the
	// epoch of that refresh (refresh_graph_values)
	int _graph_index = -1;
	unsigned _graph_epoch = 0;

	// To add: evaluation?, node count?...

	// Constructors

	// Constructor
	Node();

	// Constructor taking a board
	Node(Board* board);


	// Functions

	// Adds a child
	void add_child(Node* child, Move move);

	// Returns the number of children
	size_t children_count() const;

	// Returns the index of the child associated with the move if it exists, -1 otherwise (in the _children vector)
	//int get_child_index(Move move) const;

	// Returns the index of the first move that has not been added yet, -1 otherwise
	//int get_first_unexplored_move_index(bool fully_explored = false);

	// Returns the first move that has not been added yet
	Move get_first_unexplored_move(bool fully_explored = false);

	// Initializes the node from its board
	void init_node();

	// Flags and sorts the moves of the board if init_node left them unsorted
	void sort_pending_moves();

	// New GrogrosZero
	void grogros_zero(BoardBuffer* board_buffer, Evaluator* eval, const double alpha, const double beta, const double gamma, int nodes, int quiescence_depth, Network* network = nullptr, PositionHistory *path_history = nullptr, const clock_t max_time = 0, BackupResult* out = nullptr);

	// Explores a new move
	void explore_new_move(BoardBuffer* board_buffer, Evaluator* eval, double alpha, double beta, double gamma, int quiescence_depth, Network* network = nullptr, PositionHistory *path_history = nullptr, BackupResult* out = nullptr);

	// Explores a pseudo-random child board
	void explore_random_child(BoardBuffer* board_buffer, Evaluator* eval, double alpha, double beta, double gamma, int quiescence_depth, Network* network = nullptr, PositionHistory *path_history = nullptr, DagExcl* dag_excl = nullptr, Move forced = Move(), BackupResult* out = nullptr);

	// Backs up this node's value from its children for the current path
	// (repetition children = draw, `over` replaces the descended child's value)
	// Returns the chosen move (null = stand pat kept)
	Move backup_value(double alpha, double beta, bool consider_standpat, const PositionHistory* path, const Move& over_move, const BackupResult* over, BackupResult* out);

	// MCTS-Solver step: proves this node from its children's proven results
	void solver_update();

	// Returns the most explored child move
	Move get_most_explored_child_move();

	// Display continuation move: most explored (ties: searched value),
	// proven terminal wins first; value-argmax fallback when unexplored.
	Move get_display_continuation_move() const;

	// True for a move that mates at once. The search never visits a finished position: such a move has
	// no visit at all, so a list sorted or filtered by visits must look for it
	bool mates_now(const ChildLink& link) const;

	// Resets the node and its children, and deletes them all
	void reset(bool recursive = true);

	// Returns the exploration variations
	string get_exploration_variants(const double alpha, const double beta, bool main = true, bool quiescence = false, int max_depth = 500, PositionHistory* chain = nullptr);

	// Returns the depth of the principal variation
	int get_main_depth(const double alpha, const double beta, int max_depth = 500, PositionHistory* chain = nullptr);

	// Returns the number of iterations per second
	int get_ips() const;

	// Quiescence search integrated into the exploration
	int quiescence(BoardBuffer* board_buffer, Evaluator* evaluator, int depth, double search_alpha, double search_beta, int alpha = -INT_MAX, int beta = INT_MAX, Network* network = nullptr, bool evaluate_threats = true, int beta_margin = 0, PositionHistory *path_history = nullptr);
	//void grogros_quiescence(Buffer* buffer, Evaluator* eval, int depth);

	// Returns the number of fully explored child nodes
	int get_fully_explored_children_count() const;

	// Returns the sum of the children's node counts
	int count_children_nodes() const;

	// Returns the total node count
	int get_total_nodes() const;

	// Evaluates the position
	void evaluate_position(Evaluator* evaluator, bool display = false, Network* network = nullptr, bool game_over_check = true, bool static_only = false);

	// Returns a pseudo-random child node (depending on the evaluations and the node count)
	Move pick_random_child(const double alpha, const double beta, const double gamma, const DagExcl* dag_excl = nullptr, const PositionHistory* path = nullptr);

	// Returns the score of a move. Alpha raises the weight of the evaluation, beta raises the weight of the win rate
	// (path: children repeating a position of the search path are scored as draws)
	MoveScoreList get_move_scores(const double alpha, const double beta, const bool consider_standpat = false, const int qdepth = -100, int precomputed_max_eval = INT_MIN, double precomputed_max_avg_score = 0.0, const PositionHistory* path = nullptr) const;

	// Returns the value of the node
	double get_node_score(const double alpha, const double beta, const int max_eval, const double max_avg_score, const bool player, Evaluation *custom_eval = nullptr) const;

	// Returns the move with the best score
	// (path / over_move+over_eval: same per-path substitutions as backup_value)
	Move get_best_score_move(const double alpha, const double beta, const bool consider_standpat = false, const int qdepth = -100, const PositionHistory* path = nullptr, const Move& over_move = Move(), const Evaluation* over_eval = nullptr, bool stored = false);

	// Minimal quiescence (without storing the nodes)
	int minimal_quiescence(Evaluator* eval, int depth, double search_alpha, double search_beta, int alpha = -INT_MAX, int beta = INT_MAX, Network* network = nullptr);

	// Functions to add: destruction of the children and of itself...

	// Destructor: TODO (delete every dynamic array...)
	// Every board of the buffer will have to be freed

	// Destructor
	~Node();
};

// Phase 6: RAII guard for the per-node spinlock. Engaged ONLY when
// g_shared_tree is set (zero-cost branch otherwise). Protocol: a thread
// holds AT MOST ONE node lock at a time (never nested: no lock is held
// across quiescence/grogros recursion), so DAG cycles cannot deadlock.
// Every iteration/mutation of a node's _children map happens under that
// node's lock in shared mode; child NODE fields are read lock-free
// (racy-benign aligned words, SMP-standard last-writer-wins).
struct NodeLock {
	Node* n;
	bool on;
	explicit NodeLock(Node* node) : n(node), on(g_shared_tree) { if (on) n->lock_node(); }
	explicit NodeLock(const Node* node) : n(const_cast<Node*>(node)), on(g_shared_tree) { if (on) n->lock_node(); }
	~NodeLock() { if (on) n->unlock_node(); }
	NodeLock(const NodeLock&) = delete;
	NodeLock& operator=(const NodeLock&) = delete;
};


class NodeBuffer {
public:

	// Has the buffer been initialized?
	bool _init = false;

	// Length of the buffer
	int _length = 0;

	// Array of nodes
	Node* _nodes;

	// Iterator, to shorten the search for a free node index
	int _iterator = -1;

	// Free list: stack of free node indices (O(1) allocation and release)
	std::vector<int> _free_indices;

	// True during reset()/remove(): the release hooks must not push back
	bool _bulk_resetting = false;

	// Is the buffer full? (O(1))
	bool is_full() const { return _free_indices.empty(); }

	// Pushes a released index back (called from the recycling hooks)
	void free_index(int index) { _free_indices.push_back(index); }

	// Default constructor
	NodeBuffer();

	// Constructor taking the size of the buffer (in bytes)
	explicit NodeBuffer(size_t);

	// Allocates n nodes
	void init(int length = 10000000, bool display = true);

	// Returns the index of the first free node in the buffer
	int get_first_free_index();

	// Frees all the memory
	void remove();

	// Resets the buffer
	bool reset();

	// Returns the first node available in the buffer
	Node* get_first_free_node();

	// DEBUG *** displays the state of the buffer (how many nodes are in use)
	void display_buffer_state() const;
};

extern thread_local NodeBuffer monte_node_buffer;

// Logs "buffer full" once per saturation session
extern thread_local bool g_buffers_full_logged;
// #11 Plan A - active probe + TT write-back in the main search.
// Default OFF: current behaviour byte for byte, A/B on the same binary.
extern bool g_tt_main_search;

// #11 Plan B - transposition DAG (node sharing). Runtime A/B: OFF here, turned on by
// the front ends (GUI::_tt_node_dag, g_runner_use_dag, cli.cpp search/solve).
// OFF = the plain tree. Not meant to be ON with g_tt_main_search.
extern bool g_tt_node_dag;

// Periodic exact game-value refresh of the DAG (refresh_graph_values in
// exploration_diag.cpp). Every g_dag_exact_every iterations, 0 = adaptive.
extern int g_dag_exact_every;
// Iterations until the next exact refresh, given the nodes reached by the last one (0 = none
// yet). Shared by grogros_zero and the GUI worker, which refreshes between its batches.
int dag_refresh_period(long long last_reach);
// Number of refresh_graph_values calls on this thread (cost diagnostics and tests)
extern thread_local long long g_dag_refresh_count;
// Reachable graph size seen by the last refresh on this thread
extern thread_local int g_dag_last_reach;
// Set by callers that search in small batches (GUI worker): skips the full refresh
// at the end of the outermost grogros_zero call while it is not due yet
extern thread_local bool g_dag_skip_final_refresh;

// #11 Plan B - Zobrist key -> LIVE Node*. Distinct from transposition_table
// (the evaluation TT). Read and populated only when g_tt_node_dag is set. Same
// kind of map as Node::_children (robin_map, exploration.h:43).
// thread_local: parallel workers own separate trees (Phase 6).
extern thread_local robin_map<uint64_t, Node*> node_map;
// Phase 6: guards node_map find/insert/erase under the shared tree
// (per-thread maps need no lock, but the mutex makes shared use safe;
// uncontended cost is negligible vs a quiescence).
extern std::mutex g_node_map_mutex;
// TEMPORARY claim counter (remove after).
extern std::atomic<long long> g_dbg_claims;
// TEMPORARY shared-mode serialization probe (remove after): when
// OPTI_SERIALIZE is set, one global mutex serializes whole grogros_zero
// calls. If shared results recover, corruption is concurrency-induced;
// if still broken, it's a shared-protocol logic bug.
extern std::recursive_mutex g_serialize_mutex;

// Virtual loss weight (Lazy SMP): each in-flight descent counts as this many
// visits in pick_random_child. OPTI_VLOSS=N overrides (default 4).
extern int g_virtual_loss;


// #11 Plan B - diagnostic report (one line, toggle-gated). Called after every
// grogros_zero batch from the GUI when g_tt_node_dag is set.
void dag_debug_report();

// O(1) free-list recycling of a DETACHED node (no parent left) and of its
// board. The single point of passage (spec section 5). To be called ONLY on a
// node that is detached for good, NEVER on a node that is reset and then reused
// in place (the load_FEN root / the "else" branch of play-move) -> double free otherwise.
void recycle_detached_node(Node* node);

// Subtrees dropped by a played move or a search reset, freed later. Freeing a
// big tree costs ~0.5 us (tree) to ~1.5 us (DAG) per node: done on the GUI
// thread it froze the board for seconds after a long think. The GUI detaches
// on its thread (O(root children)) and its worker drains before searching.
// The owner serialises detach/drain with any search on these arenas.
struct DeferredFree {
	// Dropped subtrees, and former roots the graph still links to: the sweep frees them only
	// if the live root does not reach them
	std::vector<Node*> pending;
	// Nodes found unreachable by a drain that was stopped, still to be freed
	std::vector<Node*> dead;
	bool empty() const { return pending.empty() && dead.empty(); }
	// Detaches every child of `parent` except `keep` (nullptr: all of them) and
	// queues those no other parent references. Does not clear parent->_children.
	void detach_children(Node* parent, const Move* keep);
	// Frees the queued subtrees: every node of this thread's arena that
	// `live_root` no longer reaches. Stops early once `running` is false (the
	// GUI waits for the worker before it shows a move); the next call goes on.
	// Returns true when nothing is left: allocate nothing in the arena before.
	bool drain(Node* live_root, const std::atomic<bool>* running = nullptr);
};
