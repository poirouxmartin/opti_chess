// Panel around the board (gui_panel.cpp, ui.cpp), without a window: what the tabs show and what a
// click asks for. The drawing itself is checked by driving the real GUI.
#include <gtest/gtest.h>
#include <algorithm>
#include <cstring>
#include "gui.h"
#include "zobrist.h"

TEST(Ui, EveryTextHasBothLanguages) {
	for (const UiString& s : UI_STRINGS) {
		ASSERT_NE(s.en, nullptr);
		ASSERT_NE(s.fr, nullptr) << s.en;
		EXPECT_GT(strlen(s.en), 0u);
		EXPECT_GT(strlen(s.fr), 0u) << s.en;
	}
}

// WCAG AA (4.5) for every pair of text and background the panel uses
TEST(Ui, TextContrastMeetsAA) {
	const struct { const char* name; Color text, back; } pairs[] = {
		{ "text on page", ui::TEXT, ui::BG }, { "text on tile", ui::TEXT, ui::TILE }, { "text on button", ui::TEXT, ui::TILE_RAISED },
		{ "dim on page", ui::DIM, ui::BG }, { "dim on tile", ui::DIM, ui::TILE }, { "dim on selected row", ui::DIM, ui::TILE_RAISED },
		{ "accent on tile", ui::ACCENT_TEXT, ui::TILE }, { "accent on button", ui::ACCENT_TEXT, ui::TILE_RAISED },
		{ "main button", ui::ON_ACCENT, ui::ACCENT }, { "clock to move", ui::ON_ACCENT, ui::CHANCE_WHITE },
		{ "best arrow", ui::ON_ACCENT, ui::ACCENT_TEXT }, { "other arrow", ui::ON_ACCENT, ui::DIM },
		{ "passed on tile", ui::GOOD, ui::TILE }, { "passed on selected row", ui::GOOD, ui::TILE_RAISED },
	};
	for (auto const& p : pairs) EXPECT_GE(ui::contrast(p.text, p.back), 4.5) << p.name;
	EXPECT_NEAR(ui::contrast(BLACK, WHITE), 21.0, 0.01);
}

TEST(Ui, PageFitsAndIsCentredInEveryWindow) {
	const int sizes[][2] = { { 1280, 720 }, { 960, 540 }, { 1200, 800 }, { 1920, 1017 }, { 2560, 1080 }, { 800, 1400 } };
	for (auto const& s : sizes) {
		const Rectangle r = UiPage::fit(s[0], s[1]).map({ 0, 0, UI_PAGE_W, UI_PAGE_H });
		EXPECT_GE(r.x, -0.01f);
		EXPECT_GE(r.y, -0.01f);
		EXPECT_NEAR(r.x * 2 + r.width, s[0], 0.1) << s[0] << "x" << s[1];
		EXPECT_NEAR(r.y * 2 + r.height, s[1], 0.1) << s[0] << "x" << s[1];
		EXPECT_TRUE(r.x < 0.1f || r.y < 0.1f) << "the page touches two sides";
	}
}

// 16:9 windows, maximized or not, keep the page they always had
TEST(Ui, LayoutIsUnchangedAroundSixteenByNine) {
	const UiLayout usual;
	const int sizes[][2] = { { 1280, 720 }, { 960, 540 }, { 1920, 1017 }, { 1920, 1080 }, { 1920, 1200 }, { 2560, 1440 }, { 1500, 1000 } };
	for (auto const& s : sizes) {
		const UiLayout l = UiLayout::for_window(s[0], s[1]);
		EXPECT_EQ(l.kind, UiLayout::Kind::normal) << s[0] << "x" << s[1];
		EXPECT_EQ(l.page_w, UI_PAGE_W);
		EXPECT_EQ(l.page_h, UI_PAGE_H);
		EXPECT_EQ(l.board.width, usual.board.width);
		EXPECT_EQ(l.column_x, usual.column_x);
		EXPECT_EQ(l.column_w, usual.column_w);
	}
	EXPECT_EQ(UiLayout::for_window(0, 0).kind, UiLayout::Kind::normal); // minimized
}

// The other shapes fill the window, nothing overlaps and the board never gets smaller
TEST(Ui, LayoutFillsSquareAndWideWindows) {
	const struct { int w, h; UiLayout::Kind kind; } windows[] = {
		{ 1000, 1000, UiLayout::Kind::below }, { 1200, 1000, UiLayout::Kind::below }, { 1280, 960, UiLayout::Kind::below }, { 960, 1280, UiLayout::Kind::below },
		{ 1680, 720, UiLayout::Kind::wide }, { 3440, 1440, UiLayout::Kind::wide }, { 1440, 720, UiLayout::Kind::wide }, { 3840, 1080, UiLayout::Kind::wide },
	};
	for (auto const& window : windows) {
		SCOPED_TRACE(to_string(window.w) + "x" + to_string(window.h));
		const UiLayout l = UiLayout::for_window(window.w, window.h);
		EXPECT_EQ(l.kind, window.kind);
		const UiPage page = UiPage::fit(window.w, window.h, l.page_w, l.page_h);
		EXPECT_NEAR(page.x, 0.0f, 0.5f);
		EXPECT_NEAR(page.y, 0.0f, 0.5f);
		const float before = UiPage::fit(window.w, window.h).map(UiLayout().board).width;
		EXPECT_GE(page.map(l.board).width, before - 0.5f);
		// Left to right: chances, board, column. Top to bottom: tile, main button, navigation
		EXPECT_LE(l.bar.x + l.bar.width, l.board.x);
		EXPECT_LT(l.board.x + l.board.width, l.column_x);
		EXPECT_LT(l.column_right(), l.page_w);
		EXPECT_GE(l.column_w, 300.0f);
		EXPECT_LT(l.tile_y, l.tile_bottom);
		EXPECT_LT(l.tile_bottom, l.primary_y);
		if (l.kind == UiLayout::Kind::below) {
			EXPECT_LT(l.primary_y + 56.0f, l.nav_y);
			EXPECT_LT(l.row_bottom + 14.0f, l.report.y);
			EXPECT_LE(l.nav_y + (l.narrow ? 88.0f : 40.0f), l.report.y);
			EXPECT_LT(l.report.x + l.report.width, l.page_w);
			EXPECT_LT(l.report.y + l.report.height, l.bottom_y - 13.0f);
		}
	}
	// 1:1: 38 % larger than in the fixed page
	const UiLayout square = UiLayout::for_window(1000, 1000);
	EXPECT_NEAR(square.board.width / UiPage::fit(1000, 1000).map(UiLayout().board).width, 1.38, 0.01);
}

// The bars read the text report: every theme is found, and their sum is the static evaluation
TEST(GuiPanel, EvalThemesAddUpToTheStaticEvaluation) {
	static Evaluator evaluator;
	for (const char* fen : { "r1b1k2r/pp1nbppp/2p1pn2/q2p2B1/2PP4/2N1PN2/PP1Q1PPP/R3KB1R w KQkq - 0 8", "8/5k2/3p4/1p1Pp3/pP2Pp2/P4P2/5K2/8 b - - 30 60",
			"r4rk1/1pp2ppp/p7/8/8/8/PPP2PPP/3R1RK1 w - - 0 20" }) {
		Board b;
		b.from_fen(fen);
		Evaluation e;
		b.evaluate(&e, &evaluator, true);
		const vector<EvalTheme> themes = eval_themes(main_GUI._eval_components);
		ASSERT_EQ(themes.size(), 8u) << fen;
		int sum = 0;
		for (const EvalTheme& t : themes) {
			sum += t.total;
			EXPECT_FALSE(t.terms.empty()) << fen;
			EXPECT_EQ(t.terms.find("TOTAL"), string::npos) << fen;
		}
		EXPECT_EQ(sum, e._value) << fen;
		EXPECT_EQ(themes[0].terms.find("material: "), 0u) << fen;
		EXPECT_NE(themes[5].terms.find("king safety: "), string::npos) << fen;
	}
	EXPECT_TRUE(eval_themes("").empty());
	EXPECT_TRUE(eval_themes("CHECKMATE\n").empty());
}

TEST(GuiPanel, EvalLabel) {
	EXPECT_EQ(eval_label(40, 0), "+0.40");
	EXPECT_EQ(eval_label(-125, 0), "-1.25");
	EXPECT_EQ(eval_label(0, 0), "0.00");
	EXPECT_EQ(eval_label(40, 0, 1), "+0.4");
	EXPECT_EQ(eval_label(-4, 0, 1), "0.0"); // no sign on a rounded zero
	EXPECT_EQ(eval_label(99500000, 3), "+M3");
	EXPECT_EQ(eval_label(-99500000, -2), "-M2");
}

// The number on an arrow is the expected score of the side to move, from the WDL
TEST(GuiPanel, ArrowsShowTheScoreOfTheSideToMove) {
	EXPECT_EQ(arrow_label(true, 0.53f, 0), "53");
	EXPECT_EQ(arrow_label(false, 0.53f, 0), "47");
	EXPECT_EQ(arrow_label(true, 0.0f, 0), "0");
	EXPECT_EQ(arrow_label(true, 1.0f, 0), "100");
	EXPECT_EQ(arrow_label(true, 1.0f, 3), "+M3");
	EXPECT_EQ(arrow_label(false, 1.0f, 3), "-M3"); // White mates, Black to move
	EXPECT_EQ(arrow_label(false, 0.0f, -2), "+M2");
}

// Red for a move with few visits, then yellow, green and blue; grey without any
TEST(GuiPanel, ArrowColourFollowsTheVisits) {
	const auto same = [](const Color a, const Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; };
	EXPECT_TRUE(same(move_color(0, 100, true), GRAY));
	const Color few = move_color(1, 100, false), some = move_color(20, 100, false), half = move_color(50, 100, false), most = move_color(75, 100, false);
	EXPECT_GT(few.r, 250); EXPECT_LT(few.g, 100); EXPECT_LT(few.b, 100);
	EXPECT_GT(some.r, 250); EXPECT_GT(some.g, 250); EXPECT_LT(some.b, 100);
	EXPECT_LT(half.r, 100); EXPECT_GT(half.g, 250);
	EXPECT_GT(most.b, 250); EXPECT_GT(most.b, most.g);
}

// Every figure of the former text report stays in the Analysis tab
TEST(GuiPanel, ReportHasEveryFigure) {
	static Evaluator evaluator;
	if (!monte_board_buffer._init) { PoolSizing ps = compute_pool_sizing(); monte_board_buffer.init(ps.board_length); }
	if (!monte_node_buffer._init) { PoolSizing ps = compute_pool_sizing(); monte_node_buffer.init(ps.node_length); }
	monte_node_buffer.reset(); monte_board_buffer.reset(); node_map.clear(); transposition_table.clear();
	Board b;
	b.from_fen("r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3");
	Node root(&b);
	Board* const board = main_GUI._board;
	Node* const node = main_GUI._root_exploration_node;
	main_GUI._board = &b;
	main_GUI._root_exploration_node = &root;
	EXPECT_NE(main_GUI.report_text(false).find("SEARCH PARAMETERS"), string::npos);
	root.grogros_zero(&monte_board_buffer, &evaluator, 0.005, 5.0, 1.10, 500, 10);
	main_GUI.update_snapshot(true);
	main_GUI.refresh_snapshot();
	const string report = main_GUI.report_text(true);
	for (const char* item : { "alpha:", "beta:", "gamma:", "q_depth:", "TT main search:", "TT node DAG:", "worker:", "STATIC EVAL", "ADVANCEMENT", "CLOSED", "MATERIAL",
			"POSITIONING", "ACTIVITY", "PAWN STRUCTURE", "KING", "ENDGAME", "POSITION NATURE", "TOTAL COMPONENTS", "Time:", "Depth:", "Qdepth:", "Eval:", "Confidence:",
			"Winnable:", "WDL:", "Score:", "Tree nodes:", "N/s", "Iterations:", "I/s", "Forced:", "Forced explorations:", "TT", "boards" })
		EXPECT_NE(report.find(item), string::npos) << item;
	// The variations keep the chances and the counts of each move
	for (const char* item : { "Eval:", "WDL:", "Score:", "C:", "I:", "N:", "D:", "T:" })
		EXPECT_NE(main_GUI._tree_snapshot.exploration_variants.find(item), string::npos) << item;
	// The score of an arrow is the one of the WDL of its move
	for (auto const& arrow : main_GUI._tree_snapshot.arrows) {
		const WDL w = root._children.at(arrow.move)._node->_deep_evaluation.shown()._wdl;
		EXPECT_NEAR(arrow.eval_avg_score, w.win_chance + 0.5f * w.draw_chance, 0.01f);
	}
	main_GUI._board = board;
	main_GUI._root_exploration_node = node;
	main_GUI.invalidate_snapshot();
	recycle_detached_node(&root);
	monte_node_buffer.reset(); monte_board_buffer.reset(); node_map.clear();
}

// The Analysis tab: most explored moves, best value first, and the highlighted one is the move
// that "Play best" plays
TEST(GuiPanel, AnalysisLinesMatchTheRoot) {
	static Evaluator evaluator;
	const bool dag = g_tt_node_dag;
	if (!monte_board_buffer._init) { PoolSizing ps = compute_pool_sizing(); monte_board_buffer.init(ps.board_length); }
	if (!monte_node_buffer._init) { PoolSizing ps = compute_pool_sizing(); monte_node_buffer.init(ps.node_length); }
	for (const char* fen : { "r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3",
			"r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR b KQkq - 5 4" }) {
		monte_node_buffer.reset(); monte_board_buffer.reset(); node_map.clear(); transposition_table.clear();
		g_tt_node_dag = true;
		Board b;
		b.from_fen(fen);
		Node root(&b);
		EXPECT_TRUE(analysis_lines(root, Move(), Move()).empty());
		root.grogros_zero(&monte_board_buffer, &evaluator, 0.005, 5.0, 1.10, 2000, 10);
		const Move best = root.get_most_explored_child_move();
		const Move best_eval = root.get_best_score_move(0.005, 5.0);
		const vector<AnalysisLine> lines = analysis_lines(root, best, best_eval);
		ASSERT_EQ(lines.size(), 5u) << fen;
		int marked = 0;
		float total = 0.0f;
		for (size_t i = 0; i < lines.size(); i++) {
			if (lines[i].best) { marked++; EXPECT_EQ(lines[i].label, b.move_label(best)); }
			if (i > 0) EXPECT_GE(lines[i - 1].value * b.get_color(), lines[i].value * b.get_color()) << fen;
			EXPECT_NEAR(lines[i].wdl.win_chance + lines[i].wdl.draw_chance + lines[i].wdl.lose_chance, 1.0f, 0.01f);
			total += lines[i].share;
		}
		EXPECT_EQ(marked, 1) << fen;
		EXPECT_TRUE(std::any_of(lines.begin(), lines.end(), [&](const AnalysisLine& l) { return l.label == b.move_label(best_eval); })) << fen;
		// The least explored move is shown when it is the one with the best value
		Move rare = best;
		for (auto const& [move, link] : root._children)
			if (link._chosen_iterations < root._children.at(rare)._chosen_iterations) rare = move;
		const vector<AnalysisLine> with_rare = analysis_lines(root, best, rare);
		EXPECT_EQ(with_rare.size(), 5u);
		EXPECT_TRUE(std::any_of(with_rare.begin(), with_rare.end(), [&](const AnalysisLine& l) { return l.label == b.move_label(rare); })) << fen;
		EXPECT_GT(total, 0.0f);
		EXPECT_LE(total, 1.01f);
		EXPECT_FALSE(lines[0].line.empty()) << "no reply shown";
		recycle_detached_node(&root);
	}
	monte_node_buffer.reset(); monte_board_buffer.reset(); node_map.clear();
	g_tt_node_dag = dag;
}

// A mate is shown without the result of the game, which is wider than the column
TEST(GuiPanel, AnalysisLinesShortenAMate) {
	static Evaluator evaluator;
	if (!monte_board_buffer._init) { PoolSizing ps = compute_pool_sizing(); monte_board_buffer.init(ps.board_length); }
	if (!monte_node_buffer._init) { PoolSizing ps = compute_pool_sizing(); monte_node_buffer.init(ps.node_length); }
	monte_node_buffer.reset(); monte_board_buffer.reset(); node_map.clear(); transposition_table.clear();
	Board b;
	b.from_fen("6k1/5ppp/8/8/8/8/5PPP/R5K1 w - - 0 1");
	Node root(&b);
	root.grogros_zero(&monte_board_buffer, &evaluator, 0.005, 5.0, 1.10, 300, 10);
	const vector<AnalysisLine> lines = analysis_lines(root, root.get_most_explored_child_move(), Move());
	ASSERT_FALSE(lines.empty());
	EXPECT_EQ(lines[0].label, "Ra8#");
	EXPECT_EQ(eval_label(lines[0].value, lines[0].mate), "+M1");
	recycle_detached_node(&root);
	monte_node_buffer.reset(); monte_board_buffer.reset(); node_map.clear();
}

// After "Stop", the lines show the same values as the header and the arrows
TEST(GuiPanel, LinesFollowTheLastSnapshot) {
	static Evaluator evaluator;
	if (!monte_board_buffer._init) { PoolSizing ps = compute_pool_sizing(); monte_board_buffer.init(ps.board_length); }
	if (!monte_node_buffer._init) { PoolSizing ps = compute_pool_sizing(); monte_node_buffer.init(ps.node_length); }
	monte_node_buffer.reset(); monte_board_buffer.reset(); node_map.clear(); transposition_table.clear();
	Board b;
	b.from_fen("r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3");
	Node root(&b);
	GUI gui;
	gui._root_exploration_node = &root;
	root.grogros_zero(&monte_board_buffer, &evaluator, 0.005, 5.0, 1.10, 200, 10);
	gui.update_snapshot(true);
	root.grogros_zero(&monte_board_buffer, &evaluator, 0.005, 5.0, 1.10, 2000, 10);
	gui.update_snapshot(false); // what a stopped worker leaves
	gui.complete_snapshot();
	gui.refresh_snapshot();
	const auto& s = gui._tree_snapshot;
	ASSERT_EQ(s.lines.size(), 5u);
	for (auto const& line : s.lines) {
		if (line.best) EXPECT_EQ(line.value, s.best_move_evaluation._value);
		for (auto const& arrow : s.arrows)
			if (b.move_label(arrow.move) == line.label) EXPECT_EQ(line.value, arrow.eval_value) << line.label;
	}
	gui._root_exploration_node = nullptr;
	recycle_detached_node(&root);
	monte_node_buffer.reset(); monte_board_buffer.reset(); node_map.clear();
}

TEST(GuiPanel, AnActionIsTakenOnce) {
	GUI gui;
	int arg = -1;
	EXPECT_EQ(gui.take_action(arg), UiAction::none);
	gui.ask(UiAction::minutes, 5);
	EXPECT_EQ(gui.take_action(arg), UiAction::minutes);
	EXPECT_EQ(arg, 5);
	EXPECT_EQ(gui.take_action(arg), UiAction::none);
}

TEST(GuiPanel, PlayersAndMinutes) {
	GUI gui;
	EXPECT_FALSE(gui.is_zero(true));
	gui.toggle_zero(false);
	EXPECT_TRUE(gui.is_zero(false));
	EXPECT_FALSE(gui.is_zero(true));
	EXPECT_EQ(gui._black_title, "BOT");
	gui.toggle_zero(false);
	EXPECT_EQ(gui._black_player, "Black");
	EXPECT_EQ(gui._black_title, "");

	// "Reset clock" goes back to the chosen minutes, not to the one minute of the start
	gui.set_minutes(5);
	EXPECT_EQ(gui._time_white, 300000);
	EXPECT_EQ(gui._time_black, 300000);
	EXPECT_EQ(gui._initial_time_white, 300000);
	EXPECT_EQ(gui._initial_time_black, 300000);
}

// The end of a game on chess.com (2026-12-26): White had two seconds left on our clock, less than on
// the site. Our clock reached zero, the game was stopped and the bot never played its mate in one.
TEST(GuiPanel, OurClockDoesNotStopAGameOfASite) {
	GUI gui;
	Board b;
	b.from_fen("r5k1/1pp2pp1/7p/3b4/p2p1B1P/P2P2q1/1P4rR/R1Q3K1 w - - 0 25");
	gui._board = &b;
	for (const bool solo : { true, false }) {
		gui._binding_solo = solo;
		gui._binding_full = !solo;
		gui._time_white = -20;
		gui._time_black = 45200;
		gui._time = true;
		gui.check_flag();
		EXPECT_TRUE(gui._time) << "the site decides who lost on time";
		EXPECT_EQ(gui._time_white, 0);
		EXPECT_EQ(gui._time_black, 45200);
	}
	// A game of our own ends when a flag falls
	gui._binding_solo = gui._binding_full = false;
	gui._last_player = true;
	gui._last_move_clock = clock();
	gui.check_flag();
	EXPECT_FALSE(gui._time);
	EXPECT_EQ(gui._time_white, 0);
	gui._board = nullptr;
}

// Same game: 25...Rxh2# and 25...Rg1# both mate. The search gives no visit to a finished position, so
// both were at the end of the 46 variations and Rxh2# had neither a row nor an arrow.
TEST(GuiPanel, EveryMateInOneIsShown) {
	static Evaluator evaluator;
	if (!monte_board_buffer._init) { PoolSizing ps = compute_pool_sizing(); monte_board_buffer.init(ps.board_length); }
	if (!monte_node_buffer._init) { PoolSizing ps = compute_pool_sizing(); monte_node_buffer.init(ps.node_length); }
	monte_node_buffer.reset(); monte_board_buffer.reset(); node_map.clear(); transposition_table.clear();
	Board b;
	b.from_fen("r5k1/1pp2pp1/7p/3b4/p2p1B1P/P2P2q1/1P4rR/R1Q4K b - - 1 25");
	Node root(&b);
	GUI gui;
	gui._root_exploration_node = &root;
	root.grogros_zero(&monte_board_buffer, &evaluator, 0.005, 5.0, 1.10, 2000, 10);
	gui.update_snapshot(true);
	gui.refresh_snapshot();
	const auto& s = gui._tree_snapshot;
	EXPECT_EQ(b.move_label(s.best_move).back(), '1') << "the move the bot plays mates (0-1)";
	const vector<Move> drawn = gui.arrow_moves();
	const string first_lines = s.exploration_variants.substr(0, 250);
	for (const char* mate : { "Rxh2#", "Rg1#" }) {
		const string label = mate;
		EXPECT_TRUE(std::any_of(drawn.begin(), drawn.end(), [&](const Move& m) { return b.move_label(m).starts_with(label); })) << label << ": no arrow";
		EXPECT_TRUE(std::any_of(s.lines.begin(), s.lines.end(), [&](const AnalysisLine& l) { return l.label == label; })) << label << ": no row";
		EXPECT_NE(first_lines.find(label.substr(1)), string::npos) << label << ": not among the first variations";
	}
	EXPECT_EQ(first_lines.find("25... "), 0u) << "a mate is not a quiescence move, no parenthesis";
	gui._root_exploration_node = nullptr;
	recycle_detached_node(&root);
	monte_node_buffer.reset(); monte_board_buffer.reset(); node_map.clear();
}
