#pragma once

// GUI class (raylib): rendering and state of the analysis interface. Implementation in gui.cpp;
// the event loop and key handling are in main_gui.h.
//  - Global instance: main_GUI (declared at the bottom). draw() renders the board, variations,
//    evaluation bar/graph and statistics; init_buffers() sizes the main thread's arenas.
//  - Owns the played game (_game_tree, game_tree.h) and the analysis tree (exploration.h).
//  - Search threading: the analysis runs on a worker thread (compute_worker) created through a
//    Windows HANDLE with a 16 MB stack (quiescence recursion). The worker publishes a TreeSnapshot
//    under _snapshot_mutex; the UI thread copies it (refresh_snapshot) into _tree_snapshot, the
//    only copy the draw code reads. Other shared fields remain (B-17 in docs/ARCHITECTURE.md).
//  - Search toggles copied into the globals when an analysis starts: _tt_main_search (default off)
//    and _tt_node_dag (default on in the GUI). Debug logging with OPTI_DEBUG=1 (debug_log).
//  - worker_status_text() / buffer_status_text() are pure helpers for the status panels (unit-testable).
// See also: gui.cpp, gui_panel.cpp (tabs, player rows), gui_tests_tab.cpp, ui.h (widgets), main_gui.h, game_tree.h, exploration.h, docs/ENVIRONMENT.md.

#include "time.h"
#include <string>
#include "raylib.h"
#include <iostream>
#include <fstream>
#include <vector>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <atomic>
#include <functional>
#include <optional>
#include <process.h>
#include "board.h"
#include "game_tree.h"
#include "exploration.h"
#include "windows_tests.h"
#include "ui.h"
#include "test_bench.h"

using namespace std;

// Debug logging (enabled by OPTI_DEBUG=1 env var)
extern bool g_debug;
void debug_log(const char* fmt, ...);

// Game over flag (defined in gui.cpp, read here to block moves/banner)
extern bool main_game_over;

// Worker status line (bug #1: the analysis never goes silent). Pure function
// of the worker atomics so it is unit-testable and callable lock-free from
// draw(). The worker refines in place when arenas are full (it never parks),
// so the only states are IDLE / SEARCHING / REFINING.
inline string worker_status_text(bool running, bool capped_full, long long iters) {
	if (!running) return "worker: IDLE";
	if (capped_full)
		return "worker: REFINING (arenas full) iters=" + to_string(iters) + " - DEL to recycle";
	return "worker: SEARCHING";
}

// Search-arena occupancy block (single copy, bottom of the analysis panel).
// Fields come from the snapshot, i.e. the SEARCHING thread's own arenas
// (worker under CTRL-G, main under inline G/Enter): used = cap - free.
// Pure function for unit tests.
inline string buffer_status_text(long long boards_used, long long boards_cap,
	long long nodes_used, long long nodes_cap,
	long long tt_used, long long tt_cap, long long nodemap_used) {
	string s = "search arenas (this analysis):\nboards: " + to_string(boards_used) + "/" + to_string(boards_cap);
	if (boards_cap > 0 && boards_used >= boards_cap) s += " FULL";
	s += "\nnodes: " + to_string(nodes_used) + "/" + to_string(nodes_cap);
	if (nodes_cap > 0 && nodes_used >= nodes_cap) s += " FULL";
	s += "\nTT: " + to_string(tt_used) + "/" + (tt_cap > 0 ? to_string(tt_cap) : string("uncapped"));
	if (tt_cap > 0 && tt_used >= tt_cap) s += " FULL";
	s += "\nnodemap: " + to_string(nodemap_used);
	return s;
}

// Minimum time (ms) between two full play decisions, which stop the search: a quarter of the
// time budget of the move, so that a short clock is not spent waiting for the next check
inline double play_check_period(const double budget_ms) { return min(1000.0, 0.25 * budget_ms); }

// Period of the forced exploration that means "off" (g_forced_every, exploration.h)
constexpr int FORCED_OFF = 1 << 30;

// One row of the Analysis tab. Values and chances are White's, like everywhere in the GUI
struct AnalysisLine {
	string label;       // the move
	string line;        // the expected replies
	int value = 0;
	int mate = 0;       // moves to mate, 0 if none
	WDL wdl{};
	float share = 0.0f; // part of the root visits
	bool best = false;  // the move "Play best" plays
};

// The max_lines most explored root moves, best value first. `best` (the move to play) and
// `best_eval` (the move whose value the header shows) are always among them.
// Same preconditions as update_snapshot (tree locked or worker stopped)
vector<AnalysisLine> analysis_lines(const Node& root, const Move& best, const Move& best_eval, size_t max_lines = 5, int plies = 5);

// One theme of the static evaluation, White's value in centipawns
struct EvalTheme {
	int total = 0;
	string terms; // its lines of the text report
};

// Themes of _eval_components (Board::evaluate, display mode), in the order of the report: material,
// placement, activity, tactics, pawns, king, endgame, nature. Empty when the game is over
vector<EvalTheme> eval_themes(const string& components);

// What the evaluation part of the Analysis tab shows
enum class EvalView { bars, terms, report };

// Number at the end of an arrow: expected score of the side to move out of 100 (wins + half of the
// draws, from the WDL), or "+M3" / "-M2" when it mates / gets mated. avg_score is White's
string arrow_label(bool player, float avg_score, int mate);

// Colour of an arrow, by its part of the visits: red (few), orange, yellow, green, cyan, blue, violet
// (nearly all); grey for a move seen by the quiescence only
Color move_color(int explorations, int total_explorations, bool is_quiescence);

// "+0.40", "-1.25", "0.00", "+M3", "-M2" (mate: is_eval_mate(value))
string eval_label(int value, int mate, int decimals = 2);

// TODO: add const in a lot more places

// GUI
class GUI {
public:
	// Variables

	// Dimensions of the window
	int _screen_width = 1280;
	int _screen_height = 720;

	// Displayed board
	Board *_board = nullptr;

	// Should the display be drawn?
	bool _draw = true;

	// Should the moves be clicked through the chess.com binding?
	bool _click_bind = false;

	// Automatic play mode bound to chess.com
	bool _binding_full = false; // To read every move of the game
	bool _binding_solo = false; // To read only the moves of the player at the bottom

	// Time interval between two chess.com checks
	int _binding_interval_check = 100;

	// Time of the last check
	clock_t _last_binding_check = clock();

	// Move read by the binding
	Move _binding_move;

	// Coordinates of the board on chess.com
	int _binding_left = 108; // (+10 with an evaluation bar)
	int _binding_top = 219;
	int _binding_right = 851;
	int _binding_bottom = 962;

	// Coordinates of the board for the binding
	//SimpleRectangle _binding_coord;

	// Initial time of the players
	//clock_t _initial_time_white = 180000;
	//clock_t _initial_time_black = 180000;
	clock_t _initial_time_white = 60000;
	clock_t _initial_time_black = 60000;

	// Time of the players
	clock_t _time_white;
	clock_t _time_black;

	// Increment
	clock_t _time_increment_white = 0;
	clock_t _time_increment_black = 0;

	//clock_t _time_increment_white = 15000;
	//clock_t _time_increment_black = 15000;

	// Grogros analysis mode
	bool _grogros_analysis = false;

	// Is the clock enabled?
	bool _time = false;

	// For time management
	clock_t _last_move_clock;

	// Player to move at the last check (for the clocks)
	bool _last_player = true;

	// Text for the timers
	TextBox _white_time_text_box;
	TextBox _black_time_text_box;

	// Parameters of the Monte Carlo search
	//double _alpha = 0.0075;
	//double _beta = 2.5;
	//double _gamma = 0.65;
	double _alpha = 0.005; // Raises the weight of the evaluation (self-play tested: +126 Elo vs 0.00001)
	//double _alpha = 0.00001; // Raises the weight of the evaluation
	double _beta = 5.0; // Raises the weight of the win rate
	double _gamma = 1.10; // Raises the diversity of the explored moves

	// Depth of the search
	//int _quiescence_depth = 4; // Looks at every check and capture
	//int _quiescence_depth = 6;
	int _quiescence_depth = 10;
	//int _max_depth = 10; // Only for the stand pats on the remaining checks and captures

	bool _explore_checks = true; // FIXME? do the checks really have to be explored?
	bool _tt_main_search = false; // #11 Plan A - TT in the main search (runtime A/B, default OFF)
	bool _tt_node_dag = true; // #11 Plan B - transposition DAG (default ON since 2026-12-25, docs/DAG-ANALYSIS-2212.md section 10; key O toggles)

	// Have the player names been added to the PGN?
	bool _named_pgn = false;
	bool _timed_pgn = false;

	// PGN display

	// TODO: a player class with name, elo, country, url, title...
	// Players
	string _white_player = "White";
	string _black_player = "Black";

	// FEN of the initial position
	string _initial_fen;

	// FEN of the current position
	string _current_fen;

	// PGN of the game
	string _pgn;

	// Time control
	string _time_control;

	// Global PGN
	string _global_pgn;

	// Titles of the players
	string _white_title;
	string _black_title;

	// Elo of the players
	string _white_elo;
	string _black_elo;

	// URL of the players (for the images)
	string _white_url;
	string _black_url;

	// Country of the players
	string _white_country;
	string _black_country;

	// Date of the game
	string _date;

	// Elo of GrogrosZero
	string _grogros_zero_elo = "2300";

	// Bot name of GrogrosZero
	string _grogros_zero_name = "GrogrosZero";

	// Version of GrogrosZero
	string _grogros_zero_version = "1.0";

	// Evaluator used to display the evaluation
	Evaluator* _grogros_eval = new Evaluator();
	//Evaluator* _grogros_eval = new Evaluator(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);

	// Syncs bench env overrides (OPTI_GAMMA/ALPHA/VLOSS/TT_MAIN) into members.
	void sync_bench_env();

	// Position selected in the GUI
	Pos _selected_pos = Pos(-1, -1);

	// Position clicked in the GUI
	Pos _clicked_pos = Pos(-1, -1);

	// Position of the mouse
	Vector2 _mouse_pos;

	// Position of the right-clicked square
	Pos _right_clicked_pos = { -1, -1 };

	// Pending promotion: a pawn reached the last rank, waiting for the
	// user to pick Q/R/B/N in the overlay picker
	bool _promotion_pending = false;
	Move _promotion_move;
	uint8_t _promotion_choices[4] = { PROMO_QUEEN, PROMO_ROOK, PROMO_BISHOP, PROMO_KNIGHT };
	int _promotion_choice_count = 0;

	// Is the mouse clicked?
	bool _clicked = false;

	// Vector of the GrogrosZero arrows: a vector of moves
	vector<Move> _grogros_arrows;

	// TODO: threads (for the parallelization)
	// GUI thread

	// GrogrosZero thread
	thread _thread_grogros_zero;

	// Threads for the child boards of GrogrosZero
	vector<thread> _threads_grogros_zero;

	// --- Background computation thread ---
	// Uses Windows HANDLE with 16MB stack (std::thread defaults to 1MB, too small for quiescence recursion)
	void* _compute_thread_handle = nullptr;
	std::atomic<bool> _compute_running{ false };
	std::atomic<bool> _compute_done{ false };
	std::mutex _tree_mutex;
	// Subtrees dropped by play/reset, freed by the worker before its next
	// search (under _tree_mutex): a played move shows at once after a long think
	DeferredFree _deferred_free;
	double _compute_budget_s = 0.1;
	// Worker heartbeat (clock of last finished iteration) for the stillborn
	// watchdog in grogros_analysis.
	std::atomic<clock_t> _worker_heartbeat{ 0 };
	clock_t _compute_start_clock = 0;
	// Restart backoff: worker sets when its arena is full (exit-0 churn
	// otherwise: 6+/s stop/start with zero progress). Cleared on any
	// productive iteration; restart gated by cooldown below.
	std::atomic<bool> _worker_blocked_full{ false };
	clock_t _restart_cooldown_until = 0;
	// Persistent worker wakeup (condition_variable: no windows.h in this TU).
	std::mutex _work_mutex;
	std::condition_variable _work_cv;
	// Creates the persistent worker thread (+wake event) if needed. The
	// thread self-inits its GB arenas then idles: call at startup so the
	// first analysis doesn't stall on construction (see compute_worker).
	void ensure_worker_thread();
	// Wake generation (sticky notification): a bare notify can fire while
	// the worker hasn't reached wait() yet and is then lost forever
	// (stuck-true, no progress, watchdog blind because heartbeat is stale
	// but nonzero). The counter never loses a wakeup.
	std::atomic<unsigned long long> _wake_gen{ 0 };
	// Worker phase for hang diagnosis (0=wait 1=search 2=snapshot 3=park).
	std::atomic<int> _worker_phase{ 0 };
	std::atomic<clock_t> _phase_since{ 0 };
	// Position epoch: bumped (main thread, worker stopped) on every tree
	// mutation; the worker clears its hint maps when it changes. Plain
	// counter (never written concurrently with a live worker).
	long long _position_epoch = 0;
	// Last full play evaluation on this position (clock, 0 = none yet): play_grogros_zero_move
	// stops the search at most every play_check_period while the bot waits.
	clock_t _last_play_eval = 0;
	// Position the bot was last asked to play (_position_epoch) and since when (clock)
	long long _play_epoch = -1;
	clock_t _play_start_clock = 0;

	// Snapshot of tree state for consistent display during background computation
	// Filled by update_snapshot, copied by the UI thread once per frame (refresh_snapshot)
	struct TreeSnapshot {
		Move best_move;
		Move best_eval_move;
		Evaluation best_evaluation;
		Evaluation best_move_evaluation; // deep eval of most-explored child (bench verdict)
		Evaluation static_evaluation; // root static (stand-pat fallback display)
		string exploration_variants; // computed under lock (never walked in draw)
		vector<AnalysisLine> lines; // rows of the Analysis tab
		int main_depth = 0;
		int children_count = 0;
		int got_moves = 0;
		int quiescence_depth = 0;
		// Measured throughput (GLOBAL average: total work since this analysis
		// started / wall-clock elapsed). Unlike _time_spent which nests
		// per-node intervals (x depth) and never resets between moves.
		float nps = 0.0f;
		float ips = 0.0f;
		string tt_stats; // worker's table (main's is empty during analysis)
		clock_t snap_t0_clock = 0; // analysis start (fresh snapshot base)
		long long snap_base_node_allocs = 0; // cumulative allocs at t0
		long long snap_base_iters = 0; // root iterations at t0
		int iterations = 0;
		int nodes = 0;
		int time_spent = 0;
		float avg_score = 0.0f;
		// Buffer occupancy for the panel (bug #1 "au moins": sizes + FULL
		// flags in the UI). Filled by update_snapshot() on the searching
		// thread (worker's arenas under worker search, main's under inline
		// search), read lock-free in draw(). used = cap - free.size().
		long long arena_boards_used = 0;
		long long arena_boards_cap = 0;
		long long arena_nodes_used = 0;
		long long arena_nodes_cap = 0;
		long long tt_used = 0;
		long long tt_cap = 0; // 0 = never init'ed on this thread (uncapped)
		long long nodemap_used = 0;
		bool valid = false;
		bool board_player = false;
		// Arrow data: move + chosen_iterations for each child
		struct ArrowEntry {
			Move move;
			int chosen_iterations;
			int child_iterations;
			bool is_best_move;
			bool is_best_eval_move;
			int eval_value;
			float eval_avg_score;
			bool mates; // at once: no visit, shown all the same
		};
		vector<ArrowEntry> arrows;
		// Header display rule: show the BEST line found (best score), not the
		// most-visited move (visit counts drive play, not display). Without
		// this the header lags on visits: e.g. a freshly found mate stays
		// buried in the variants while the header still shows the old
		// most-visited eval. Falls back to the most-visited eval when no
		// scored move is available yet.
		const Evaluation& display_evaluation() const {
			if (!best_eval_move.is_null_move() && best_evaluation._evaluated)
				return best_evaluation;
			return best_move_evaluation;
		}
	};
	TreeSnapshot _tree_snapshot;   // UI thread's copy (refresh_snapshot), the only one draw code reads
	TreeSnapshot _snapshot_work;   // filled by update_snapshot (worker, or UI with the worker stopped)
	TreeSnapshot _snapshot_published; // last complete snapshot, guarded by _snapshot_mutex
	std::mutex _snapshot_mutex;
	void refresh_snapshot();
	void invalidate_snapshot();

	// Search tree, variations played in the PGN
	GameTree _game_tree;

	// Number of FPS
	int _max_fps = 180;
	int _target_fps = 60;
	clock_t _last_drawing_time = 0;

	// Background of the scrolling text
	Color _background_text_color = ui::TILE;

	// Colours of the board
	Color _board_color_light = { 180, 150, 115, 255 };
	Color _board_color_dark = { 109, 75, 54, 255 };

	// Highlight colour of the squares
	Color _highlight_color = { 255, 255, 100, 150 };

	// Selection colour of the squares
	Color _select_color = { 50, 225, 50, 100 };

	// Colour of the squares of the last played move
	Color _last_move_color = { 220, 150, 50, 125 };

	// Colour of the pre-move square
	Color _pre_move_color = { 220, 30, 30, 125 };

	// Colour of the arrows
	Color _arrow_color = { 255, 225, 0, 150 };

	// Colour of the sliders
	Color _slider_color = { 200, 200, 200, 100 };
	Color _slider_background_color = { 100, 100, 100, 75 };

	// Thickness of the arrows (relative to the size of a square)
	float _arrow_scale = 0.125f;
	float _arrow_thickness = 50.0f;

	// Are the arrows displayed? (not when the user wants to play against the AI, for instance)
	bool _drawing_arrows = true;

	// Node percentage above which a move is shown
	float _arrow_rate = 0.03f;

	// Whether the initialization has been done
	bool _loaded_resources = false;

	// Textures and images
	Image _piece_images[12];
	Texture2D _piece_textures[12];

	// Icon
	Image _icon;

	// Grogros's head
	Image _grogros_image;
	Texture2D _grogros_texture = {};

	// Cursor
	Image _cursor_image;
	Texture2D _cursor_texture;
	float _cursor_size = 64.0f;

	// Mini pieces
	Image _mini_piece_images[12];
	Texture2D _mini_piece_textures[12];
	int _mini_piece_size;

	// Sounds
	Sound _move_sound;
	Sound _castle_sound;
	Sound _check_sound;
	Sound _capture_sound;
	Sound _checkmate_sound;
	Sound _stalemate_sound;
	Sound _game_begin_sound;
	Sound _game_end_sound;
	Sound _promotion_sound;

	// Board, in pixels (set by resize_GUI)
	float _board_size;
	float _board_padding_x;
	float _board_padding_y;

	// Size of the pieces
	float _tile_size;
	float _piece_size;
	float _piece_scale = 0.8f;

	// Shader for the selected piece
	Shader _selected_shader;

	// Text font
	Font _text_font;

	// Shader for the text
	Shader _text_shader;

	// Font for the chess symbols
	Font _chess_font;

	// Spacing between the characters
	float _font_spacing = 0.03f;

	// Orientation of the board
	bool _board_orientation = true;

	// Highlighted squares
	int _highlighted_array[8][8]
	{
		{0, 0, 0, 0, 0, 0, 0, 0},
		{0, 0, 0, 0, 0, 0, 0, 0},
		{0, 0, 0, 0, 0, 0, 0, 0},
		{0, 0, 0, 0, 0, 0, 0, 0},
		{0, 0, 0, 0, 0, 0, 0, 0},
		{0, 0, 0, 0, 0, 0, 0, 0},
		{0, 0, 0, 0, 0, 0, 0, 0},
		{0, 0, 0, 0, 0, 0, 0, 0} 
	};

	// Computation of the number of visited nodes
	int _visited_nodes;

	// Time computation
	clock_t _begin_time;

	// Panel around the board (gui_panel.cpp)
	Ui _ui;
	UiLayout _layout; // follows the shape of the window (resize_GUI)
	UiTab _tab = UiTab::analysis;
	bool _show_details = true; // Analysis tab: evaluation and variations, or the table of the best lines
	EvalView _eval_view = EvalView::bars;
	int _open_theme = 0; // index in eval_themes
	float _details_slider = 0.0f;
	float _terms_slider = 0.0f;
	float _variants_slider = 0.0f;
	float _pgn_slider = 0.0f;
	UiAction _ui_action = UiAction::none;
	int _ui_action_arg = 0;
	Txt _message = Txt::count;
	clock_t _message_until = 0;

	// Tests tab (gui_tests_tab.cpp). TestView: in the order of TestBench::Job
	enum class TestView { positions, puzzles, review, match };
	TestBench _tests;
	TestView _test_view = TestView::positions;
	bool _test_detail = false; // narrow column: detail of the position instead of the list
	int _test_first_row = 0;   // scroll of the list of the page

	// Pre-move
	//int pre_move[4] = { -1, -1, -1, -1 };

	// Evaluation to show on the evaluation bar
	float _global_eval = 0.0f;
	string _global_eval_text = "+0.0";

	// WDL
	WDL _wdl;

	// Piece values for the GUI display (nothing/king, pawn, knight, bishop, rook, queen)
	const int _piece_GUI_values[6] = { 0, 1, 3, 3, 5, 9 };

	// Missing material
	const int _base_material[6] = { 0, 8, 2, 2, 2, 1 };
	int _missing_w_material[6] = { 0, 0, 0, 0, 0, 0 };
	int _missing_b_material[6] = { 0, 0, 0, 0, 0, 0 };

	// Alphabet of size 8
	const string _abc8 = "abcdefgh";

	// Arrows on the chessboard
	vector<vector<int>> _arrows_array;

	// Evaluation components to display in the GUI
	string _eval_components;

	// Grey
	const Color _gray = { 100, 100, 100, 255 };

	// Node of the exploration tree
	Node *_root_exploration_node = nullptr;

	// Number of nodes per frame for the exploration
	const int _nodes_per_frame = 1000;

	// Symbols of the pieces
	const string P_symbol = "\xC4\x80";
	const string N_symbol = "\xC4\x81";
	const string B_symbol = "\xC4\x82";
	const string R_symbol = "\xC4\x83";
	const string Q_symbol = "\xC4\x84";
	const string K_symbol = "\xC4\x85";
	const string p_symbol = "\xC4\x86";
	const string n_symbol = "\xC4\x87";
	const string b_symbol = "\xC4\x88";
	const string r_symbol = "\xC4\x89";
	const string q_symbol = "\xC4\x8A";
	const string k_symbol = "\xC4\x8B";

	// Chess websites
	vector<ChessSite> _chess_sites;

	// Current chess website
	ChessSite _current_site;

	// Sounds to use
	string _sounds_path = "resources/sounds/lisp/";

	// Size of the buffers: adaptive sizing at startup
	// (compute_pool_sizing from the available physical RAM - cf. buffer.h)

	// Constructors

	// Default
	GUI();

	// Functions

	// Sets up the chess.com binding for a new game (and gets ready to play with GrogrosZero)
	bool new_bind_game();

	// Sets up the chess.com binding to analyse a new game
	bool new_bind_analysis();

	// Builds the global PGN
	bool update_global_pgn();

	// Updates the time control of the PGN
	bool update_time_control();

	// Starts the clock
	void start_time();

	// Stops the clock
	void stop_time();

	// Flag fall: a clock at zero ends the game, except on a chess site, which keeps the real clock
	void check_flag();

	// Updates the clocks of the players
	void update_time();

	// Resets the PGN
	bool reset_pgn();

	// Updates the date of the PGN
	bool update_date();

	// Starts the GrogrosZero threads
	//bool thread_grogros_zero(Evaluator* eval, int nodes);

	// Runs Grogros on a thread
	//bool grogros_zero_threaded(Evaluator* eval, int nodes);

	// Logs the board geometry ("[geom] ...") and the live position ("[pos] <tag> fen=..."):
	// scripts/gui_drive.ps1 maps squares and asserts on them
	void log_geometry() const;
	void log_position(const char* tag) const;

	// Replaces root + live board with a fresh pool-owned copy of `position`
	// (worker stopped and _tree_mutex held by the caller)
	bool install_position(const Board& position);

	// Clears the search tree but keeps the live position intact: Node::reset
	// wipes its board's key, history and en passant column (same preconditions)
	void reset_search_keep_board();

	// Draws the arrows from the values of the Monte Carlo algorithm
	//void draw_monte_carlo_arrows();

	// Draws the arrows from the values of the Monte Carlo algorithm
	void draw_exploration_arrows();

	// Moves whose arrow is drawn, in drawing order
	vector<Move> arrow_moves() const;

	// Draws the line of an arrow, then the disc at its end with the evaluation
	void draw_arrow_line(const TreeSnapshot::ArrowEntry& arrow, Color c);
	Vector2 square_center(int row, int col) const;
	void draw_arrow_end(const TreeSnapshot::ArrowEntry& arrow, Color c, const string& label);

	// Loads the textures
	void load_resources();

	// Scales the images to the right size
	void resize_GUI();

	// Applies the new dimensions of the window
	void get_window_size();

	// Changes the arrow display mode (yes/no)
	void switch_arrow_drawing();

	// Displays a text inside a given area, with a slider
	void slider_text(const string&, float, float, float, float, float size, float* slider_value, Color t_color, float slider_width = -1.0f, float slider_height = -1.0f);

	// Returns the orientation of the board
	bool get_board_orientation() const;

	// Returns whether the mouse cursor is inside the rectangle
	bool is_cursor_in_rect(Rectangle);

	// Draws a rectangle from floating-point coordinates
	bool draw_rectangle(float, float, float, float, Color);

	// Draws a circle from floating-point coordinates
	void draw_circle(float, float, float, Color);

	// Draws a line from floating-point coordinates
	void draw_line_ex(float, float, float, float, float, Color);

	// Draws a Bezier curve from floating-point coordinates
	void draw_line_bezier(float, float, float, float, float, Color);

	// Draws a texture from floating-point coordinates
	void draw_texture(const Texture&, float, float, Color);

	// Draws the player rows, the chances bar and the tabs (gui_panel.cpp)
	void draw_panel();
	void draw_player_row(bool white, float y_mid);
	void draw_play_tab(const Rectangle& tile);
	void draw_analysis_tab(bool analysed);
	void draw_figures(const Rectangle& tile, bool analysed);
	void draw_lines(const Rectangle& r);
	// Evaluation, text report, variations or table, PGN: as many columns as the width allows
	void draw_report(const Rectangle& r, bool analysed, bool with_pgn);
	// Bars by theme, the terms of one theme or the text report (when it has no column of its own)
	void draw_evaluation(const Rectangle& r, bool analysed, bool report_beside);
	string report_text(bool analysed);
	Evaluation shown_evaluation() const;
	// White / draw / Black bar beside the board, with the evaluation, the score and the evaluation it stands for
	void draw_eval_bar(const Rectangle& bar);
	void draw_text_area(const string& text, const Rectangle& page_rect, float size, float* slider);
	float main_buttons_width() const;
	void draw_position_tab(const Rectangle& tile);
	void draw_settings_tab(const Rectangle& tile);

	void draw_tests_tab(const Rectangle& tile);
	void draw_test_positions(const Rectangle& tile);
	void draw_test_list(const Rectangle& r);
	void draw_test_detail(const Rectangle& r);
	void draw_test_puzzles(const Rectangle& tile);
	void draw_test_review(const Rectangle& tile);
	void draw_test_match(const Rectangle& tile);
	void draw_tests_title(const Rectangle& tile, Txt title, bool can_copy);
	void draw_test_figures(float x0, float y, float right, const vector<pair<string, string>>& figures);
	void draw_verdict(Verdict v, float x, float y_mid);
	void draw_progress(float x0, float y, float right, float part);
	void draw_curve(const Rectangle& r, const vector<pair<float, float>>& points, float x_max, optional<float> bound,
		const vector<int>& marks, const function<string(float)>& x_label);
	void scroll_rows(const Rectangle& r, int rows, int visible, int& first);
	void run_tests_action(UiAction action, int arg);
	void update_tests();
	void replay_pgn(const string& pgn);
	// Puts a game on the board, at the position before the move `ply`
	void load_game(const PgnGame& game, int ply);

	// A click stores an action, the loop of main_gui.h takes it and runs it
	void ask(UiAction action, int arg = 0);
	UiAction take_action(int& arg);

	// Shows a short message for a few seconds
	void notify(Txt message);

	// Does GrogrosZero play this side? / Gives the side to GrogrosZero, or back to a human
	bool is_zero(bool white) const;
	void toggle_zero(bool white);

	// Sets both clocks, and the time they go back to
	void set_minutes(int minutes);

	// Removes the highlight from every square
	void remove_highlighted_tiles();

	// Deselects
	void unselect();

	// From coordinates on the board
	void draw_simple_arrow_from_coord(int, int, int, int, float, Color);

	// Returns the square matching a position in the GUI
	Pos get_pos_from_GUI(float, float);

	// Changes the orientation of the board
	void switch_orientation();

	// Helper for the board display (returns i if board_orientation is set, 7 - i otherwise)
	int orientation_index(int) const;

	// Plays a move, keeping the GrogrosZero search
	bool play_move_keep(Move move);

	// Intercepts a user move (click or drag): opens the promotion picker
	// when the move is a pawn reaching the last rank, plays it otherwise.
	// Returns false when the move is illegal.
	bool play_user_move(int start_row, int start_col, int end_row, int end_col);

	// Completes a pending promotion with the chosen piece (PROMO_*)
	void complete_promotion(uint8_t promo_piece);

	// Cancels a pending promotion
	void cancel_promotion();

	// Handles a click while the promotion picker is open (true: consumed)
	bool handle_promotion_click();

	// Draws the promotion picker overlay
	void draw_promotion_picker();

	// Returns the type of the selected piece
	uint8_t selected_piece() const;

	// Returns the type of the piece the mouse has just clicked on
	uint8_t clicked_piece() const;

	// Starts a GrogrosZero analysis
	void grogros_analysis(int nodes = -1);

	// Runs a puzzle headlessly with the GUI's parameters, prints live results to cout.
	// next_frame runs until the search is over and returns false to give up;
	// default: draw the window (false once it is closed)
	void run_puzzle_headless(double time_s = 0.1, const std::function<bool()>& next_frame = nullptr);

	// Background computation thread: runs grogros_zero in a tight loop
	void compute_worker();

	// One batch of the worker's analysis (tree lock held, or worker stopped).
	// since_refresh: iterations since the last refresh of the graph, kept by the caller
	void search_batch(int iterations, long long& since_refresh);

	// Updates the tree snapshot from the current root node (called from worker and inline paths)
	void update_snapshot(bool heavy = true);
	// The last snapshot of a stopped worker is a light one: brings its lines, depth and variations
	// to the same state as its values. To call with the worker stopped
	void complete_snapshot();

	// Starts background computation with the given time budget
	void start_compute(double time_s);

	// Stops background computation and waits for it to finish
	void stop_compute(const char* why = "");

	// Loads a position from a FEN
	void load_FEN(const string fen, bool display = true);

	// Resets the game
	void reset_game();

	// Compares two Grogros analysis arrows
	bool compare_arrows(const Move m1, const Move m2) const;

	// Updates the bot name of GrogrosZero
	void update_grogros_zero_name();

	// Plays the GrogrosZero move or not, depending on the time left
	void play_grogros_zero_move(float time_proportion_per_move = grogros_time_share);

	// Initializes the colours of the chess websites
	void init_chess_sites();

	// Updates the binding move from the online board
	bool update_binding_move();

	// Evaluates (and displays the components)
	void evaluate_position(bool display = true, bool static_only = false);

	// Initializes the buffers
	void init_buffers() const;

	// Resets the buffers
	void reset_buffers() const;

	// Draws the GUI
	void draw();
};

// Instantiation of the global GUI
extern GUI main_GUI;