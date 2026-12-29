// Jobs of the Tests tab, run by a second, hidden copy of this program: opti_chess --job <kind> ...
// Every result is one line on the standard output, read by TestBench::on_line (test_bench.cpp).
#include "test_bench.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include "gui.h"
#include "puzzle.h"
#include "stockfish_adapter.h"
#include "uci.h"
#include "zobrist.h"

namespace {
	std::mutex output;

	// Results can come from several threads
	void say(const string& line) {
		std::lock_guard<std::mutex> lock(output);
		std::cout << "@" << line << std::endl;
	}

	Score score_of(const Board& b, const int value) { return { value, b.is_eval_mate(value) }; }

	Score score_of(const StockfishAdapter::AnalysisResult& r) { return r.is_mate ? Score{ 0, r.mate_in } : Score{ r.eval_cp, 0 }; }

	// Slots for the nodes and boards of a search: a middlegame uses up to 65 per iteration, quiescence included. A
	// full pool changes the values, so take what is needed as long as the computer has the memory
	int pool_for(const int iterations) { return std::min(70 * iterations + 100000, compute_pool_sizing().node_length); }

	string san_of_uci(const string& fen, const string& uci) {
		Board b;
		b.from_fen(fen);
		Move m;
		// The adapter can leave the end of the line after the move
		return uci_to_move(b, uci.substr(0, uci.find_first_of(" \r\n")), m) ? san_of(b, m) : "";
	}
}

// The analysis of the window on one position: same batches (GUI::search_batch), same values as on the board
static int position_job(const int iterations, const string& stockfish, const string& fen) {
	constexpr int BATCH = 100, POINTS = 40, STOCKFISH_DEPTH = 22;
	g_shared_pool_sizing.board_length = g_shared_pool_sizing.node_length = pool_for(iterations);
	g_shared_pool_sizing.tt_length = 50000;
	g_shared_pool_sizing_set = true;
	g_tt_node_dag = main_GUI._tt_node_dag;
	g_tt_main_search = main_GUI._tt_main_search;
	GUI& gui = main_GUI;
	gui.init_buffers();
	Board start;
	start.from_fen(fen);
	if (!start.fen_ok() || !gui.install_position(start)) return 1;
	gui._game_tree = GameTree(*gui._board);

	Node& root = *gui._root_exploration_node;
	const auto value_of = [&](const Move& m) {
		const auto it = root._children.find(m);
		return it == root._children.end() || it->second._node == nullptr ? 0 : it->second._node->_deep_evaluation.shown()._value;
	};
	const int step = std::max(1, iterations / POINTS / BATCH) * BATCH;
	long long since_refresh = 0;
	bool full = false;
	std::set<Move> mates;
	g_dag_last_reach = 0;
	for (int done = BATCH; done <= iterations; done += BATCH) {
		gui.search_batch(BATCH, since_refresh);
		for (auto const& [m, link] : root._children) {
			const Score s = score_of(*gui._board, value_of(m));
			if (s.mate * (gui._board->_player ? 1 : -1) > 0 && mates.insert(m).second)
				say("mate " + std::to_string(done) + " " + score_token(s) + " " + san_of(*gui._board, m));
		}
		if (!full && monte_node_buffer._free_indices.empty()) {
			full = true;
			say("full " + std::to_string(done));
		}
		if (done % step != 0 && done != iterations) continue;
		const Move best = root.get_most_explored_child_move();
		say("step " + std::to_string(done) + " " + score_token(score_of(*gui._board, value_of(best))) + " " + (best.is_null_move() ? "-" : san_of(*gui._board, best)));
	}
	vector<std::pair<int, Move>> moves;
	for (auto const& [m, link] : root._children)
		if (link._node != nullptr) moves.push_back({ (int)link._chosen_iterations, m });
	std::sort(moves.begin(), moves.end(), [](auto const& a, auto const& b) { return a.first > b.first; });
	for (auto const& [visits, m] : moves)
		say("move " + san_of(*gui._board, m) + " " + score_token(score_of(*gui._board, value_of(m))) + " " + std::to_string(visits));

	if (stockfish == "-") return 0;
	StockfishAdapter engine(stockfish);
	const auto best = engine.analyze(fen, STOCKFISH_DEPTH);
	const string best_san = san_of_uci(fen, best.best_move);
	if (best_san.empty()) return 0;
	say("sf " + best_san + " " + score_token(score_of(best)));
	for (size_t i = 0; i < moves.size() && i < 4; i++) {
		const string san = san_of(*gui._board, moves[i].second);
		if (san == best_san) continue;
		Board after(*gui._board, true, true);
		after.make_move(moves[i].second, false, true);
		if (after.is_game_over(3) != unterminated) continue;
		say("sf " + san + " " + score_token(score_of(engine.analyze(after.to_fen(), STOCKFISH_DEPTH))));
	}
	return 0;
}

// Same search as the puzzle test and the reference of docs/RELEASE.md (PuzzleRunner, fixed iterations), so
// the same results whatever the number of threads. Solved: the right move, and a value that shows the gain. OPTI_JOB_THREADS chooses it
static int puzzles_job(const string& file, const int iterations) {
	constexpr int POOL = 150000; // slots per thread; the puzzle that uses most needs 107 000
	const vector<LichessPuzzle> puzzles = load_puzzles(file);
	const char* env = getenv("OPTI_JOB_THREADS");
	const int threads = env != nullptr ? std::max(1, atoi(env)) : std::clamp((int)std::thread::hardware_concurrency() / 4, 1, 4);
	g_tt_node_dag = g_runner_use_dag; // PuzzleRunner sets it back to its former value after each search
	std::atomic<int> next{ 0 };
	const auto work = [&] {
		reset_search_state(POOL);
		Evaluator evaluator;
		for (int i; (i = next++) < (int)puzzles.size();) {
			Board b;
			b.from_fen(puzzles[i].fen);
			const Move expected = san_to_move(b, puzzles[i].san);
			const Puzzle p(puzzles[i].fen, PuzzleCategory::TACTIC, "", "", { { expected, 1.0 } });
			const PuzzleResult r = PuzzleRunner::run(p, BudgetMode::NODES, iterations, &evaluator);
			const bool solved = !expected.is_null_move() && r.score >= 0.5;
			say("puzzle " + std::to_string(i) + " " + (solved ? "1 " : "0 ") + (r.chosen_move == expected ? puzzles[i].san : r.chosen_move.is_null_move() ? "-" : san_of(b, r.chosen_move)));
		}
	};
	vector<std::thread> pool;
	for (int t = 0; t < threads; t++) pool.emplace_back(work);
	for (std::thread& t : pool) t.join();
	return puzzles.empty() ? 1 : 0;
}

// Value and best move of every position of a game, by Stockfish when it is there
static int review_job(const string& file, const int iterations, const string& stockfish) {
	constexpr int STOCKFISH_DEPTH = 16;
	std::ifstream in(file, std::ios::binary);
	std::stringstream text;
	text << in.rdbuf();
	const PgnGame game = parse_pgn(text.str());
	StockfishAdapter engine;
	if (stockfish != "-") engine = StockfishAdapter(stockfish);
	const bool external = engine.is_available();
	say("judge " + (external ? engine.name() : "GrogrosZero"));
	reset_search_state(pool_for(iterations));
	for (size_t i = 0; i < game.fens.size(); i++) {
		Board b;
		b.from_fen(game.fens[i]);
		Score score;
		string best = "-";
		const int over = b.is_game_over(3);
		if (over == white_win || over == black_win) score.mate = over == white_win ? 1 : -1;
		else if (over == unterminated) {
			if (external) {
				const auto r = engine.analyze(game.fens[i], STOCKFISH_DEPTH);
				score = score_of(r);
				best = san_of_uci(game.fens[i], r.best_move);
			}
			else {
				Puzzle p;
				p.fen = game.fens[i];
				p.category = PuzzleCategory::TACTIC;
				const PuzzleResult r = PuzzleRunner::run(p, BudgetMode::NODES, iterations);
				score = score_of(b, r.searched_eval_cp);
				if (!r.chosen_move.is_null_move()) best = san_of(b, r.chosen_move);
			}
		}
		say("pos " + std::to_string(i) + " " + score_token(score) + " " + (best.empty() ? "-" : best));
	}
	return 0;
}

// Openings of scripts/strength_match.py: each one is played twice, once with each colour
static const char* const OPENINGS[] = {
	"e4 e5 Nf3 Nc6 Bb5 a6", "e4 e5 Nf3 Nc6 Bc4 Bc5", "e4 c5 Nf3 d6 d4 cxd4 Nxd4 Nf6 Nc3 a6", "e4 c5 Nf3 Nc6 d4 cxd4 Nxd4 g6",
	"e4 e6 d4 d5 Nc3 Bb4", "e4 e6 d4 d5 Nd2 Nf6", "e4 c6 d4 d5 Nc3 dxe4 Nxe4 Bf5", "e4 d5 exd5 Qxd5 Nc3 Qa5", "e4 Nf6 e5 Nd5 d4 d6",
	"e4 d6 d4 Nf6 Nc3 g6", "d4 d5 c4 e6 Nc3 Nf6 Bg5 Be7", "d4 d5 c4 c6 Nf3 Nf6 Nc3 dxc4", "d4 Nf6 c4 e6 Nc3 Bb4", "d4 Nf6 c4 g6 Nc3 Bg7 e4 d6",
	"d4 Nf6 c4 e6 Nf3 b6", "d4 Nf6 c4 c5 d5 b5", "d4 f5 g3 Nf6 Bg2 g6", "c4 e5 Nc3 Nf6 Nf3 Nc6", "c4 c5 Nc3 Nc6 g3 g6", "Nf3 d5 g3 Nf6 Bg2 c6",
	"e4 e5 Nf3 Nf6 Nxe5 d6", "e4 e5 f4 exf4 Nf3 g5", "d4 d5 Bf4 Nf6 e3 c5", "e4 c5 c3 Nf6 e5 Nd5", "e4 e5 Nf3 Nc6 d4 exd4 Nxd4 Nf6",
};

// This version (searching here, with the time of a UCI game) against a UCI engine
static int match_job(const string& engine, const int games, const int base_ms, const int increment_ms) {
	constexpr int MAX_PLIES = 400, OPENING_COUNT = (int)(sizeof(OPENINGS) / sizeof(OPENINGS[0]));
	const auto error = [](const string& text) {
		say("error " + text);
		return 1;
	};
	ChildProcess opponent;
	string line;
	// "uci" as an argument: the mode of opti_chess_cli, ignored by the builds of scripts/old_build_uci_adapter.h
	if (!opponent.start({ engine, "uci" })) return error("cannot start");
	opponent.write_line("uci");
	if (!opponent.wait_line("uciok", line, 30000)) return error("no UCI answer");
	reset_search_state(); // as opti_chess_cli
	for (int n = 0; n < games; n++) {
		const bool new_is_white = n % 2 == 0;
		Board b;
		b.restart();
		string moves, sans;
		const auto play = [&](const Move& m) {
			moves += " " + move_to_uci(b, m);
			sans += " " + san_of(b, m);
			b.make_move(m, false, true);
		};
		std::istringstream opening(OPENINGS[n / 2 % OPENING_COUNT]);
		for (string san; opening >> san;) play(san_to_move(b, san));
		opponent.write_line("ucinewgame");
		opponent.write_line("isready");
		if (!opponent.wait_line("readyok", line, 30000)) return error("no answer between two games");

		double clock_ms[2] = { (double)base_ms, (double)base_ms }; // [white]
		string result, reason;
		const auto end = [&](const string& r, const string& why) { result = r, reason = why; };
		for (int ply = 0; result.empty(); ply++) {
			b._game_over_checked = false;
			const int over = b.is_game_over(3);
			const string win_of_other = b._player ? "0-1" : "1-0";
			if (over == white_win) { end("1-0", "mate"); break; }
			if (over == black_win) { end("0-1", "mate"); break; }
			if (over == draw || ply >= MAX_PLIES) { end("1/2-1/2", over == draw ? "draw" : "length"); break; }
			say("ply " + std::to_string(n + 1) + " " + std::to_string(ply + 1));

			const auto t0 = std::chrono::steady_clock::now();
			const string position = "position startpos moves" + moves;
			const string go = "go wtime " + std::to_string((int)clock_ms[1]) + " btime " + std::to_string((int)clock_ms[0])
				+ " winc " + std::to_string(increment_ms) + " binc " + std::to_string(increment_ms);
			const auto tokens = [](const string& s) {
				std::istringstream words(s);
				vector<string> t;
				for (string w; words >> w;) t.push_back(w);
				return t;
			};
			Move move;
			if (b._player == new_is_white) {
				Puzzle p;
				p.category = PuzzleCategory::TACTIC;
				p.fen = uci_apply_position(tokens(position), UCI_START_FEN, nullptr, &p.history);
				Board timing;
				timing.from_fen(p.fen);
				timing.game_advancement();
				uci_reopen_claimable_draw(p.fen, p.history);
				const UciBudget budget = uci_go_budget(tokens(go), b._player, timing._adv);
				move = PuzzleRunner::run(p, budget.mode, budget.budget).chosen_move;
			}
			else {
				opponent.write_line(position);
				opponent.write_line(go);
				if (!opponent.wait_line("bestmove ", line, (int)clock_ms[b._player] + 5000)) {
					if (!opponent.running()) return error("the other version stopped");
					end(win_of_other, "time");
					break;
				}
				const vector<string> answer = tokens(line);
				if (answer.size() > 1 && !uci_to_move(b, answer[1], move)) uci_to_move(b, answer[1] + "q", move); // the 2025 versions leave the queen out
			}
			b.get_moves();
			if (move.is_null_move() || !b.is_legal(move)) { end(win_of_other, "illegal"); break; }
			double& clock = clock_ms[b._player];
			clock -= std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
			if (clock < 0) { end(win_of_other, "time"); break; }
			clock += increment_ms;
			play(move);
		}
		say("game " + string(new_is_white ? "1 " : "0 ") + result + " " + reason + " |" + sans);
	}
	opponent.write_line("quit");
	return 0;
}

int run_test_job(const vector<string>& args) {
	// Same keys at every run: the same test gives the same result
	if (getenv("OPTI_SEED") == nullptr) _putenv_s("OPTI_SEED", "42");
	const auto number = [&](const size_t i) { return atoi(args[i].c_str()); };
	if (args.size() == 4 && args[0] == "position") return position_job(number(1), args[2], args[3]);
	if (args.size() == 3 && args[0] == "puzzles") return puzzles_job(args[1], number(2));
	if (args.size() == 4 && args[0] == "review") return review_job(args[1], number(2), args[3]);
	if (args.size() == 5 && args[0] == "match") return match_job(args[1], number(2), number(3), number(4));
	std::cerr << "usage: opti_chess --job position <iterations> <stockfish or -> <FEN>\n"
		"                        puzzles <file> <iterations>\n"
		"                        review <PGN file> <iterations> <stockfish or ->\n"
		"                        match <UCI engine> <games> <base ms> <increment ms>\n";
	return 2;
}
