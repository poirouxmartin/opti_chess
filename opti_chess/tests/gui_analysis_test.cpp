// Analysis and play in the GUI, without a window: the worker's own batches (GUI::search_batch) and
// GUI::play_move_keep, on Fine #70. Verdicts of the positions: Stockfish 17 (fine70_verdicts.h).
#include <gtest/gtest.h>
#include <map>
#include <random>
#include <set>
#include <thread>
#include "gui.h"
#include "uci.h"
#include "zobrist.h"
#include "exploration.h"
#include "fine70_verdicts.h"

static const char* const FINE70 = "8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1";

// Runs `body` on its own thread, hence with its own small arenas, and restores the globals
template <class F> static void with_gui(const char* fen, const int pool, F body) {
	const PoolSizing prev_sizing = g_shared_pool_sizing;
	const bool prev_set = g_shared_pool_sizing_set, prev_dag = g_tt_node_dag, prev_tt = g_tt_main_search, prev_abort = g_search_abort;
	g_shared_pool_sizing.board_length = g_shared_pool_sizing.node_length = pool;
	g_shared_pool_sizing.tt_length = 50000;
	g_shared_pool_sizing_set = true;
	g_tt_node_dag = true;
	g_tt_main_search = false;
	GUI* const gui = new GUI(); // never deleted: its worker thread, when used, runs until the process ends
	std::thread ui([&] {
		gui->init_buffers();
		Board start;
		start.from_fen(fen);
		ASSERT_TRUE(gui->install_position(start));
		gui->_game_tree = GameTree(*gui->_board);
		body(*gui);
	});
	ui.join();
	g_shared_pool_sizing = prev_sizing;
	g_shared_pool_sizing_set = prev_set;
	g_tt_node_dag = prev_dag;
	g_tt_main_search = prev_tt;
	g_search_abort = prev_abort;
}

// The worker from its start to its stop after `iterations`, on this thread; `after` runs where the
// GUI shows the values: after each batch
template <class F> static void analyse(GUI& gui, const int iterations, F after) {
	g_search_abort.store(false);
	node_map.clear();
	transposition_table.clear();
	ASSERT_TRUE(gui._deferred_free.drain(gui._root_exploration_node));
	long long since_refresh = 0;
	g_dag_last_reach = 0;
	for (int done = 100; done <= iterations; done += 100) {
		gui.search_batch(100, since_refresh);
		after(done);
	}
}

static Move move_of(GUI& gui, const string& uci) {
	for (auto const& [m, link] : gui._root_exploration_node->_children)
		if (link._node != nullptr && move_to_uci(*gui._board, m) == uci) return m;
	return Move();
}

// Fine #70, one analysis left running. The values shown between two exact refreshes of the graph drifted:
// Kb1, the only winning move, fell to 0 while the draws Ka2 and Kb2 rose to +974, again and again,
// whatever the time spent. From 10000 iterations (the bound of Endgame.Fine70ExactDagSolvesLadder) on,
// every value the GUI shows must be the right one, past the 210000 nodes of the report.
TEST(GuiAnalysis, Fine70ValuesStayRightWhateverTheTime) {
	with_gui(FINE70, 250000, [](GUI& gui) {
		int wrong = 0, shown = 0, lowest_win = INT_MAX, highest_draw = INT_MIN;
		analyse(gui, 230000, [&](const int done) {
			if (done < 10000) return;
			for (auto const& [m, link] : gui._root_exploration_node->_children) {
				if (link._node == nullptr) continue;
				const int value = link._node->_deep_evaluation._value;
				const bool wins = move_to_uci(*gui._board, m) == "a1b1";
				if (wins) lowest_win = min(lowest_win, value);
				else highest_draw = max(highest_draw, value);
				shown++;
				if (wins ? value < 400 : value >= 200) {
					if (wrong++ < 5) cout << "  wrong at " << done << ": " << move_to_uci(*gui._board, m) << " " << value << endl;
				}
			}
		});
		cout << "  nodes " << gui._root_exploration_node->_nodes << ", values shown " << shown << ", wrong " << wrong
			<< ", lowest Kb1 " << lowest_win << ", highest other " << highest_draw << endl;
		EXPECT_GE(gui._root_exploration_node->_nodes, 210000);
		EXPECT_EQ(wrong, 0);
	});
}

// Then the analysis is stopped and moves are played: White any move shown as winning, Black any move,
// with or without more analysis in between. No move shown as winning may be a draw, and no reply of
// Black may be shown as holding (0) when the position is lost.
TEST(GuiAnalysis, Fine70MovesShownAsWinningKeepTheWin) {
	int checked = 0, unknown = 0, false_wins = 0, false_draws = 0, stopped = 0, plies = 0;
	for (int seed = 0; seed < 8; seed++) {
		with_gui(FINE70, 60000, [&](GUI& gui) {
			std::mt19937 rng(seed);
			// Returns the number of lost positions shown as a draw; they count when `iterations` was enough
			auto check = [&](const int iterations) {
				int draws_shown = 0;
				// Played twice, a position is a true draw the next time: the table no longer tells who wins
				for (auto const& [key, count] : gui._board->_positions_history) if (count >= 2) return 0;
				for (auto const& [m, link] : gui._root_exploration_node->_children) {
					if (link._node == nullptr) continue;
					Board b = *gui._board;
					b.make_move(m, false, true);
					const int verdict = fine70_verdict(b.to_fen());
					const int value = link._node->_deep_evaluation._value;
					if (verdict == -2) { unknown++; continue; }
					checked++;
					const bool false_win = verdict <= 0 && value >= 200;
					// Black's moves only: among White's, the search does not spend time on every other way to win
					const bool shown_holding = !gui._board->_player && verdict == 1 && abs(value) < 50;
					draws_shown += shown_holding;
					const bool false_draw = shown_holding && iterations >= 10000;
					false_wins += false_win;
					false_draws += false_draw;
					if ((false_win || false_draw) && false_wins + false_draws <= 5)
						cout << "  seed " << seed << (false_win ? " false win " : " false draw ") << value << " after " << iterations << ": " << b.to_fen() << endl;
				}
				return draws_shown;
			};
			const int first = 10000 + (int)(rng() % 20) * 100;
			analyse(gui, first, [](int) {});
			check(first);
			static const int more[] = { 0, 0, 100, 500, 2000, 4000 };
			for (int ply = 0; ply < 16; ply++, plies++) {
				if (gui._root_exploration_node->_children.empty()) analyse(gui, 500, [](int) {});
				const bool white = gui._board->_player;
				vector<Move> choices;
				for (auto const& [m, link] : gui._root_exploration_node->_children)
					if (link._node != nullptr && (!white || link._node->_deep_evaluation._value >= 200)) choices.push_back(m);
				if (choices.empty()) { stopped++; break; }
				ASSERT_TRUE(gui.play_move_keep(choices[rng() % choices.size()]));
				if (gui._board->_got_moves <= 0) break;
				check(0);
				const int n = more[rng() % 6];
				if (n > 0) {
					analyse(gui, n, [](int) {});
					// Not found yet: 10000 iterations must find it, the bound of the analysis above
					if (check(n) > 0) { analyse(gui, 10000, [](int) {}); check(10000); }
				}
			}
		});
	}
	cout << "  plies " << plies << ", values checked " << checked << " (outside the table " << unknown << "), false wins " << false_wins
		<< ", false draws " << false_draws << ", games without a winning move left " << stopped << endl;
	EXPECT_GT(checked, 500);
	EXPECT_EQ(false_wins, 0);
	EXPECT_EQ(false_draws, 0);
	EXPECT_EQ(stopped, 0);
}

// After 1...Kf6 2.Kg3 Ke7 only 3.Kh4 wins, back to a position already played once: not a draw, the rule
// asks for three. The analysis showed 0, as if Ke7 held. A bot in a game keeps the search rule (second
// occurrence), it plays better with it.
TEST(GuiAnalysis, AMoveBackToAPlayedPositionStillWins) {
	with_gui("8/4k3/3p4/p2P1p2/P2P1P1K/8/8/8 b - - 0 10", 60000, [](GUI& gui) {
		const auto play = [&](std::initializer_list<const char*> moves) {
			for (const char* uci : moves) {
				analyse(gui, 300, [](int) {});
				const Move move = move_of(gui, uci);
				ASSERT_FALSE(move.is_null_move()) << uci;
				ASSERT_TRUE(gui.play_move_keep(move)) << uci;
			}
		};
		const auto value = [&] {
			analyse(gui, 6000, [](int) {});
			return gui._root_exploration_node->_deep_evaluation._value;
		};
		play({ "e7f6", "h4g3", "f6e7" });
		EXPECT_GE(value(), 400) << "second occurrence";
		EXPECT_EQ(move_to_uci(*gui._board, gui._root_exploration_node->get_most_explored_child_move()), "g3h4");
		gui._white_player = gui._grogros_zero_name;
		EXPECT_NEAR(value(), 0, 50) << "in a game of the bot";
		gui._white_player = "White";
		play({ "g3h4", "e7f6", "h4g3", "f6e7" });
		EXPECT_NEAR(value(), 0, 50) << "third occurrence: a true draw";
	});
}

// A shared node carries the counters of the line that created it. The board of the game took them: the
// PGN of 2026-12-27 has no moves 29 and 44 and two moves 33, and the 50-move clock was as wrong.
TEST(GuiAnalysis, PlayedMovesKeepTheCountersOfTheGame) {
	with_gui(FINE70, 60000, [](GUI& gui) {
		Board game;
		game.from_fen(FINE70);
		for (const char* uci : { "a1b1", "a7b8", "b1c2", "b8c7", "c2b3", "c7b7", "b3c2", "b7a7", "c2b2", "a7b7" }) {
			analyse(gui, 2000, [](int) {});
			const Move move = move_of(gui, uci);
			ASSERT_FALSE(move.is_null_move()) << uci;
			ASSERT_TRUE(gui.play_move_keep(move)) << uci;
			game.make_move(move, false, true);
			EXPECT_EQ(gui._board->to_fen(), game.to_fen()) << uci;
		}
	});
}

// Two games of 2026-12-27: the user plays the moves of an older version by hand, on another clock. Its
// clock here reached zero and the bot played no more. Its own flag still ends the game.
TEST(GuiAnalysis, BotPlaysOnWhenItsOpponentsClockIsAtZero) {
	with_gui("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 50000, [](GUI& gui) {
		gui._white_player = gui._grogros_zero_name;
		gui._time_white = 20000;
		gui._time_black = 60;
		gui._last_player = true;
		gui.start_time();
		int bot_moves_at_zero = 0;
		const auto t0 = std::chrono::steady_clock::now();
		while (bot_moves_at_zero < 2 && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(20)) { // the frame loop of main_gui.h
			gui.check_flag();
			gui.grogros_analysis(0);
			if (gui._board->_player) {
				const bool at_zero = gui._time_black <= 0;
				gui.play_grogros_zero_move();
				if (at_zero && !gui._board->_player) bot_moves_at_zero++;
			}
			else if (gui._time_black <= 0) {
				Board b(*gui._board, true, true);
				b.get_moves();
				ASSERT_TRUE(gui.play_move_keep(b._moves[0]));
			}
			gui.update_time();
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		gui.stop_compute(__FUNCTION__);
		EXPECT_EQ(bot_moves_at_zero, 2) << gui._board->to_fen();
		EXPECT_TRUE(gui._time);
		EXPECT_EQ(gui._time_black, 0);
		gui._time_white = -5;
		gui.check_flag();
		EXPECT_FALSE(gui._time) << "the bot's own flag ends the game";
		EXPECT_EQ(gui._time_white, 0);
	});
}

// The same two games: 23.Rd6 was played on a value (+152) given by 23...Rxd6, seen 166 times out of
// 9134, whose refutation 24...Rc2+ had 2 visits. The reply that gives its value to a position is the
// next one searched while it has less than half of the visits. Positions where White lost value.
TEST(GuiAnalysis, TheReplyGivingTheValueIsCheckedFirst) {
	const char* const games[] = {
		"2rqk2r/1ppbb1p1/2n1p3/1N1p1pNp/p2P1n1P/P2BPQ2/1PP2PP1/R3K2R w KQk - 0 14",
		"2r2r2/1p3k2/2p1p1p1/n2p1pPp/3P1Q2/qP2P3/4BPP1/1R3K1R w - - 0 24",
		"4n3/4k3/4p1p1/5pP1/1rB2P1R/1P2K3/6P1/8 w - - 1 46",
		"2rr4/1p3pkp/p3pp2/2P5/1P2p3/P3P2P/4KPP1/3R3R w - - 4 23",
	};
	int nodes = 0, others = 0;
	for (const char* fen : games) {
		with_gui(fen, 60000, [&](GUI& gui) {
			analyse(gui, 3000, [](int) {});
			std::set<Node*> seen;
			vector<Node*> stack = { gui._root_exploration_node };
			while (!stack.empty()) {
				Node* const node = stack.back();
				stack.pop_back();
				if (!seen.insert(node).second || node->_iterations < 100) continue;
				const int color = node->_board->get_color();
				const Node* best = nullptr;
				Move best_move;
				bool tied = false;
				for (auto const& [m, link] : node->_children) {
					if (link._node == nullptr) continue;
					stack.push_back(link._node);
					const int diff = best == nullptr ? 1 : (link._node->_deep_evaluation._value - best->_deep_evaluation._value) * color;
					if (diff > 0) { best = link._node; best_move = m; tied = false; }
					else if (diff == 0) tied = true;
				}
				if (best == nullptr || tied || !best->_can_explore || best->_iterations * 2 >= node->_iterations) continue;
				nodes++;
				for (int i = 0; i < 4; i++) others += !(node->pick_random_child(0.005, 5.0, 1.10) == best_move);
			}
		});
	}
	cout << "  positions " << nodes << ", searches given to another reply " << others << endl;
	EXPECT_GT(nodes, 20);
	EXPECT_EQ(others, 0);
}

// 1r2qrk1/... after 22...: every move of Black loses, the scores shown must say so. A value of +16 or +15 came
// with a score of 0.88 (f5) or 0.82 (Qe7): the quiescence search gave a refuted move the bound of its window as
// a value, equal to the best move, and the node took the uncertainty of the refuted one.
TEST(GuiAnalysis, AWonValueIsShownWithAWonScore) {
	with_gui("1r2qrk1/p1p2p2/6p1/2bP4/P5Q1/1P3N2/2P3P1/R1B2K1R b - - 2 22", 150000, [](GUI& gui) {
		int shown = 0, wrong = 0;
		float lowest = 1.0f;
		analyse(gui, 24000, [&](const int done) {
			if (done < 2000) return;
			for (auto const& [m, link] : gui._root_exploration_node->_children) {
				if (link._node == nullptr) continue;
				const Evaluation e = link._node->_deep_evaluation.shown();
				if (e._value < 1400) continue;
				shown++;
				lowest = min(lowest, e._avg_score);
				if (e._avg_score < 0.97f && wrong++ < 5)
					cout << "  wrong at " << done << ": " << move_to_uci(*gui._board, m) << " " << e._value << " score " << e._avg_score << endl;
			}
		});
		cout << "  scores shown " << shown << ", wrong " << wrong << ", lowest " << lowest << endl;
		EXPECT_GT(shown, 1000);
		EXPECT_EQ(wrong, 0);
	});
}

// Same game, a few moves later: the end of the variation. 29.Qxf8+ (+6) or 29.Qe7+ (a queen for nothing) had the
// value of the best move, 29.Qxg6 (+18), and was the move shown.
TEST(GuiAnalysis, ARefutedCaptureIsNotTheMoveShown) {
	with_gui("1r2kr2/p1p1b1Q1/5pp1/3P4/P7/1P3N2/2P3P1/R1B2K2 b - - 1 27", 150000, [](GUI& gui) {
		analyse(gui, 5000, [](int) {});
		Board target;
		target.from_fen("4kr2/prp3Q1/3b1ppB/3P4/P7/1P3N2/2P3P1/R4K2 w - - 4 29");
		std::set<Node*> seen;
		vector<Node*> stack = { gui._root_exploration_node };
		int found = 0;
		while (!stack.empty()) {
			Node* const node = stack.back();
			stack.pop_back();
			if (!seen.insert(node).second) continue;
			for (auto const& [m, link] : node->_children) if (link._node != nullptr) stack.push_back(link._node);
			if (node->_board->_zobrist_key != target._zobrist_key || node->_children.empty()) continue;
			found++;
			EXPECT_EQ(move_to_uci(*node->_board, node->get_display_continuation_move()), "g7g6");
			for (auto const& [m, link] : node->_children)
				if (move_to_uci(*node->_board, m) == "g7f8") {
					EXPECT_LT(link._node->_deep_evaluation._value, node->_deep_evaluation._value) << "a bound under the best move";
				}
		}
		EXPECT_GT(found, 0);
	});
}

// A mate shown is a promise: "the winner mates in N moves from here". Checked by brute force.
static bool forced_mate(const Board& position, const bool white_mates, const int n) {
	// Per position and winner: fewest moves known to be enough, most moves known not to be
	static std::map<pair<uint64_t, bool>, pair<int, int>> known;
	const auto [entry, fresh] = known.try_emplace({ position._zobrist_key, white_mates }, INT_MAX, -1);
	if (n >= entry->second.first) return true;
	if (n <= entry->second.second) return false;
	const auto learn = [&](const bool mates) {
		if (mates) entry->second.first = min(entry->second.first, n);
		else entry->second.second = max(entry->second.second, n);
		return mates;
	};
	Board b = position;
	b.get_moves();
	b.is_game_over(3);
	if (b._game_over_value != unterminated) return learn(b._game_over_value == (white_mates ? white_win : black_win));
	const bool attacks = b._player == white_mates;
	if (attacks && n == 0) return learn(false);
	for (int i = 0; i < b._got_moves; i++) {
		Board next = b;
		next.make_move(b._moves[i], false, true);
		if (forced_mate(next, white_mates, n - attacks) == attacks) return learn(attacks);
	}
	return learn(!attacks);
}

// Every node of the graph showing a mate must keep the promise: the side that mates has a move to a shorter
// mate, the other side has no move to anything but a mate as short. Short mates without that support (read
// from the table by the quiescence) are played out. True everywhere = every mate shown really ends in mate.
struct MateAudit { int shown = 0, broken = 0, longest = 0; };
static void audit_mates(Node* root, MateAudit& audit) {
	std::set<Node*> seen;
	vector<Node*> stack = { root };
	while (!stack.empty()) {
		Node* const n = stack.back();
		stack.pop_back();
		if (!seen.insert(n).second) continue;
		for (auto const& [m, link] : n->_children) if (link._node != nullptr) stack.push_back(link._node);
		const int value = n->_deep_evaluation._value;
		if (n->_is_terminal || 10LL * abs(value) <= mate_value) continue;
		const bool white_mates = value > 0, attacks = n->_board->_player == white_mates;
		const int moves = abs(n->_board->is_eval_mate(value));
		int good = 0;
		for (auto const& [m, link] : n->_children) {
			if (link._node == nullptr) continue;
			const int v = link._node->_deep_evaluation._value;
			if (10LL * abs(v) <= mate_value || (v > 0) != white_mates) continue;
			good += (link._node->_is_terminal ? 0 : abs(link._node->_board->is_eval_mate(v))) <= moves - attacks;
		}
		audit.shown++;
		audit.longest = max(audit.longest, moves);
		if (attacks ? good > 0 : good == n->_board->_got_moves) continue;
		if (moves <= 7 && forced_mate(*n->_board, white_mates, moves)) continue;
		if (audit.broken++ < 5) cout << "  mate in " << moves << " not backed: " << n->_board->to_fen() << endl;
	}
}

// 8/8/7k/5K2/8/6P1/8/8 w (mate in 20): +M9 after a long analysis, then +M1 on moves that mated nothing, the king
// going round for ever. A mate was stored as the number of the move that mates; the graph shares a position between
// paths of different lengths, so that number meant nothing for the other paths.
TEST(GuiAnalysis, AMateShownIsReallyForced) {
	MateAudit all;
	for (const auto& [fen, iterations] : std::initializer_list<pair<const char*, int>>{
		{ "8/8/8/3k4/8/8/8/KQ6 w - - 0 1", 20000 },
		{ "8/8/8/3k4/8/8/8/KR6 w - - 0 1", 40000 },
		{ "1k6/8/1K1P4/8/8/8/8/8 w - - 3 16", 20000 },
		{ "8/8/8/8/1p2k3/8/3r4/1K6 w - - 0 40", 20000 },
		{ "8/8/4k3/8/8/3QK3/8/6r1 w - - 0 1", 30000 },
		{ "8/8/3k4/8/8/3K4/3RR3/8 w - - 0 1", 20000 },
		{ "6k1/5ppp/8/8/8/8/1r3PPP/R5K1 w - - 0 1", 2000 },
		{ "r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR w KQkq - 4 4", 2000 } })
		with_gui(fen, 60000, [&](GUI& gui) {
			MateAudit audit;
			analyse(gui, iterations, [&](const int done) { if (done % 5000 == 0 || done == iterations) audit_mates(gui._root_exploration_node, audit); });
			cout << "  " << fen << ": " << audit.shown << " mates shown, longest " << audit.longest << ", broken " << audit.broken << ", arenas full " << (monte_board_buffer.is_full() || monte_node_buffer.is_full()) << endl;
			all.shown += audit.shown;
			all.broken += audit.broken;
		});
	EXPECT_GT(all.shown, 1000);
	EXPECT_EQ(all.broken, 0);
}

// The same promise, kept over the board as in the report: the analysis shows a mate in N, the best moves shown are
// played in the same tree for both sides, and the mate is there within N moves.
TEST(GuiAnalysis, TheMateShownIsPlayedInTime) {
	with_gui("8/8/2k5/4K3/8/1Q6/8/8 w - - 13 22", 150000, [](GUI& gui) {
		analyse(gui, 60000, [](int) {});
		const auto best_line = [&] { return analysis_lines(*gui._root_exploration_node, Move(), Move(), 50).front(); };
		const int announced = best_line().mate;
		ASSERT_GT(announced, 0) << "no mate found";
		// The text of the variations counts from the same position as the arrows and the header
		const string text = gui._root_exploration_node->get_exploration_variants(0.005, 5.0);
		int shortest = INT_MAX;
		for (size_t at = 0; (at = text.find("Eval: +M", at)) != string::npos; at++) shortest = min(shortest, atoi(text.c_str() + at + 8));
		EXPECT_EQ(shortest, announced);
		int moves = 0;
		while (gui._board->_got_moves > 0 && moves <= announced) {
			if (gui._root_exploration_node->_children.empty()) analyse(gui, 500, [](int) {});
			Move best;
			int value = INT_MIN;
			for (auto const& [m, link] : gui._root_exploration_node->_children) {
				const int v = link._node == nullptr ? INT_MIN : link._node->_deep_evaluation._value * gui._board->get_color();
				if (v > value) { value = v; best = m; }
			}
			moves += gui._board->_player;
			cout << "  " << move_to_uci(*gui._board, best) << " +M" << best_line().mate << endl;
			ASSERT_TRUE(gui.play_move_keep(best));
		}
		EXPECT_EQ(gui._board->is_game_over(3), white_win) << gui._board->to_fen();
		EXPECT_LE(moves, announced);
	});
}
