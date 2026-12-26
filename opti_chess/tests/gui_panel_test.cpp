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

TEST(GuiPanel, EvalLabel) {
	EXPECT_EQ(eval_label(40, 0), "+0.40");
	EXPECT_EQ(eval_label(-125, 0), "-1.25");
	EXPECT_EQ(eval_label(0, 0), "0.00");
	EXPECT_EQ(eval_label(40, 0, 1), "+0.4");
	EXPECT_EQ(eval_label(-4, 0, 1), "0.0"); // no sign on a rounded zero
	EXPECT_EQ(eval_label(99500000, 3), "+M3");
	EXPECT_EQ(eval_label(-99500000, -2), "-M2");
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
