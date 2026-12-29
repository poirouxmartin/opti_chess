// Tests tab of the GUI, without its drawing (test_bench.h): lists, criteria, PGN, results of the jobs, and the
// jobs themselves in the real program (TestBenchJob, opti_chess.exe built beside this one).
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include "../test_bench.h"

namespace fs = std::filesystem;
using Job = TestBench::Job;

namespace {
	string read_all(const string& path) {
		std::ifstream in(path, std::ios::binary);
		std::stringstream text;
		text << in.rdbuf();
		return text.str();
	}

	const string LIST = find_upwards("resources/tests/positions.txt");

	TestPosition result(const string& expected, const string& best, const Score score) {
		TestPosition p;
		p.fen = "8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1";
		p.expected = expected;
		p.stockfish = { { "Kb1", { 0, 34 } }, { "Ka2", {} } };
		p.curve = { { 100, {}, "Ka2" }, { 200, score, best } };
		return p;
	}

	// A folder of its own for the files the tab writes, with the real list inside
	class TestBenchFiles : public ::testing::Test {
	protected:
		fs::path before = fs::current_path(), folder;
		void SetUp() override {
			ASSERT_FALSE(LIST.empty());
			const string list = read_all(LIST);
			folder = fs::temp_directory_path() / ("opti_test_bench_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
			fs::create_directories(folder / "resources/tests");
			std::ofstream(folder / "resources/tests/positions.txt", std::ios::binary) << list;
			fs::current_path(folder);
		}
		void TearDown() override {
			fs::current_path(before);
			std::error_code error;
			fs::remove_all(folder, error);
		}
		// The job is a program that ends at once: the lines come from the test
		static void no_job(TestBench& bench) { bench.program = "C:/Windows/System32/hostname.exe"; }
		static void wait_end(TestBench& bench, const int seconds) {
			for (int i = 0; i < 100 * seconds && bench.job() != Job::none; i++) {
				bench.poll();
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			}
		}
	};
}

TEST(TestBenchList, ShippedPositionsAreValid) {
	const vector<TestPosition> list = parse_positions(read_all(LIST));
	ASSERT_EQ(list.size(), 13u);
	for (const TestPosition& p : list) {
		Board b;
		b.from_fen(p.fen);
		EXPECT_TRUE(b.fen_ok()) << p.name;
		EXPECT_FALSE(p.stockfish.empty()) << p.name;
		for (const MoveScore& m : p.stockfish) EXPECT_FALSE(san_to_move(b, m.san).is_null_move()) << p.name << " " << m.san;
		for (const Condition& c : check_conditions(p)) {
			std::istringstream words(c.text);
			string word;
			words >> word;
			if (word == "best")
				while (words >> word) EXPECT_FALSE(san_to_move(b, word).is_null_move()) << p.name << " " << word;
			else EXPECT_TRUE(word == "value" || word == "draw" || word == "no") << p.name << " " << c.text;
		}
		const TestPosition again = parse_positions(position_line(p))[0];
		EXPECT_EQ(position_line(again), position_line(p));
	}
}

TEST(TestBenchList, BrokenLinesAreLeftAside) {
	EXPECT_TRUE(parse_positions("# comment\n\nA|b|c|not a position|draw|\nA|b\nA|b|c|8/8/8/8/8/8/8/8 w - - 0 1|draw|").empty());
}

TEST(TestBenchCriteria, EachConditionIsChecked) {
	EXPECT_EQ(check_position(result("best Kb1; value >= 4", "Kb1", { 486, 0 })), Verdict::pass);
	EXPECT_EQ(check_position(result("best Kb1; value >= 4", "Kb1", { 0, 21 })), Verdict::pass);
	EXPECT_EQ(check_position(result("best Kb1; value >= 4", "Kb1", { 399, 0 })), Verdict::fail);
	EXPECT_EQ(check_position(result("best Kb1; value >= 4", "Kb2", { 486, 0 })), Verdict::fail);
	EXPECT_EQ(check_position(result("best Kb2 Kb1", "Kb1", {})), Verdict::pass);
	EXPECT_EQ(check_position(result("value < 0", "Kb1", { -24, 0 })), Verdict::pass);
	EXPECT_EQ(check_position(result("value < 0", "Kb1", {})), Verdict::fail);
	EXPECT_EQ(check_position(result("draw", "Kb1", { -49, 0 })), Verdict::pass);
	EXPECT_EQ(check_position(result("draw", "Kb1", { 50, 0 })), Verdict::fail);
	EXPECT_EQ(check_position(result("no mate", "Kb1", { 900, 0 })), Verdict::pass);
	EXPECT_EQ(check_position(result("no mate", "Kb1", { 0, -4 })), Verdict::fail);
	EXPECT_EQ(check_position(result("stockfish", "Kb1", {})), Verdict::pass);
	EXPECT_EQ(check_position(result("stockfish", "Ka2", {})), Verdict::fail);
	EXPECT_EQ(check_position(result("stockfish", "Kb2", {})), Verdict::open); // no value for this move
	EXPECT_EQ(check_position(result("vaule > 3", "Kb1", { 900, 0 })), Verdict::open); // mistyped: never good
	EXPECT_EQ(check_position(TestPosition()), Verdict::none);
}

TEST(TestBenchCriteria, FalseMateSeenOnTheWayCounts) {
	TestPosition p = result("no mate", "Kb1", {});
	p.moves = { { "g5", { 0, -1 }, 1 } }; // mated after a bad move: a real mate
	EXPECT_EQ(check_position(p), Verdict::pass);
	p.mates = { { 100, { 0, 4 }, "Ka2" } };
	EXPECT_EQ(check_position(p), Verdict::fail);
	EXPECT_NE(bug_report(p).find("Mate shown from iteration 100: Ka2 White mates in 4"), string::npos);
}

// Position 18: the engine must find Qc2 and does not yet. The criterion is the same as without the prefix
TEST(TestBenchCriteria, KnownFailureStaysAFailure) {
	TestPosition p = result("known failure: best Kb2", "Kb1", { 100, 0 });
	EXPECT_TRUE(known_failure(p));
	ASSERT_EQ(check_conditions(p).size(), 1u);
	EXPECT_EQ(check_conditions(p)[0].text, "best Kb2");
	p.verdict = check_position(p);
	EXPECT_EQ(p.verdict, Verdict::fail);
	EXPECT_NE(bug_report(p).find("Result: WRONG (known failure)"), string::npos);
	p.curve.back().best = "Kb2"; // found: nothing holds it back
	EXPECT_EQ(check_position(p), Verdict::pass);
	EXPECT_FALSE(known_failure(result("best Kb2", "Kb1", {})));
	for (const TestPosition& q : parse_positions(read_all(LIST)))
		if (q.name.rfind("#18", 0) == 0) EXPECT_EQ(q.expected, "known failure: best Qc2");
}

// Two criteria not chosen yet: both are shown, neither counts
TEST(TestBenchCriteria, UndecidedIsNeitherGoodNorBad) {
	const TestPosition p = result("undecided: best Kb2 or no mate", "Kb1", { 100, 0 });
	EXPECT_EQ(check_position(p), Verdict::open);
	const vector<Condition> c = check_conditions(p);
	ASSERT_EQ(c.size(), 2u);
	EXPECT_EQ(c[0].text, "best Kb2");
	EXPECT_EQ(c[0].verdict, Verdict::fail);
	EXPECT_EQ(c[1].text, "no mate");
	EXPECT_EQ(c[1].verdict, Verdict::pass);
}

TEST(TestBenchCriteria, ReportHoldsWhatIsNeededToReplayTheBug) {
	TestPosition p = result("best Kb1; value >= 4", "Ka2", { 12, 0 });
	p.moves = { { "Ka2", { 12, 0 }, 150 }, { "Kb1", { 0, 0 }, 50 } };
	p.verdict = check_position(p);
	const string report = bug_report(p);
	for (const char* part : { "8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1", "Result: WRONG", "Expected: best Kb1 (WRONG)", "Stockfish: Kb1 White mates in 34", "GrogrosZero: Ka2 +0.12", "200: Ka2 +0.12" })
		EXPECT_NE(report.find(part), string::npos) << part << "\n" << report;
	string label;
	double bound = 0.0;
	EXPECT_TRUE(expected_bound(p, label, bound));
	EXPECT_EQ(label, ">= +4");
	EXPECT_EQ(bound, 4.0);
}

TEST(TestBenchScore, TokensComeBackTheSame) {
	for (const Score& s : { Score{ 486, 0 }, Score{ -24, 0 }, Score{}, Score{ 0, 21 }, Score{ 0, -4 } }) EXPECT_EQ(parse_score(score_token(s)), s);
	EXPECT_EQ(score_token({ 0, 21 }), "#+21");
}

TEST(TestBenchSan, MovesOfAllKinds) {
	const auto uci = [](const string& fen, const string& san) {
		Board b;
		b.from_fen(fen);
		const Move m = san_to_move(b, san);
		return m.is_null_move() ? string("-") : string{ (char)('a' + m.start_col), (char)('1' + m.start_row), (char)('a' + m.end_col), (char)('1' + m.end_row) };
	};
	const string castles = "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1";
	EXPECT_EQ(uci(castles, "O-O"), "e1g1");
	EXPECT_EQ(uci(castles, "0-0-0"), "e1c1");
	EXPECT_EQ(uci(castles, "Rxa8+"), "a1a8");
	const string bishop = "r3k1nr/ppp2ppp/1b1p1q2/n3p3/1PB1P1b1/2P2N2/3P1PPP/RNBQ1RK1 w kq - 0 9";
	EXPECT_EQ(uci(bishop, "bxa5"), "b4a5"); // a pawn, not the bishop
	EXPECT_EQ(uci(bishop, "Bxf7+"), "c4f7");
	const string rooks = "4k3/8/8/8/R6R/8/8/4K3 w - - 0 1";
	EXPECT_EQ(uci(rooks, "Rad4"), "a4d4");
	EXPECT_EQ(uci(rooks, "Rhd4"), "h4d4");
	EXPECT_EQ(uci(rooks, "Rd5"), "-");
	Board b;
	b.from_fen("1r5k/P7/8/8/8/8/8/4K3 w - - 0 1");
	EXPECT_EQ(san_of(b, san_to_move(b, "axb8=Q+")), "axb8=Q+");
	EXPECT_EQ(san_of(b, san_to_move(b, "a8=N")), "a8=N");
	EXPECT_EQ(san_of(b, san_to_move(b, "a8")), "a8=Q"); // piece left out: a queen
}

TEST(TestBenchPgn, ReadsTheMainLineOnly) {
	const PgnGame g = parse_pgn("[White \"A\"]\n[Black \"B\"]\n[Result \"1-0\"]\n\n"
		"1. e4 { [%clk 0:03:00] } e5 $1 2. Nf3 (2. f4 exf4 (2... d5) 3. Nf3) 2... Nc6 ; end of line\n3.Bb5 a6 4. O-O?! 1-0\n");
	EXPECT_EQ(g.white, "A");
	EXPECT_EQ(g.black, "B");
	EXPECT_EQ(g.result, "1-0");
	EXPECT_EQ(g.error, "");
	EXPECT_EQ(g.sans, (vector<string>{ "e4", "e5", "Nf3", "Nc6", "Bb5", "a6", "O-O" }));
	EXPECT_EQ(g.fens.size(), g.moves.size() + 1);
}

TEST(TestBenchPgn, StartPositionWrongNumbersAndBadMove) {
	const PgnGame g = parse_pgn("[FEN \"8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1\"]\n\n7. Kb1 9... Kb7 Kc1 Kc9 Kd1");
	EXPECT_EQ(g.sans, (vector<string>{ "Kb1", "Kb7", "Kc1" }));
	EXPECT_EQ(g.error, "Kc9");
	EXPECT_TRUE(parse_pgn("").moves.empty());
	EXPECT_TRUE(parse_pgn("no chess here").moves.empty());
	EXPECT_EQ(parse_pgn("[FEN \"nothing\"]\n\n1. e4").error, "FEN");
}

TEST(TestBenchPgn, OnlyTheFirstGameOfAFile) {
	const PgnGame g = parse_pgn("[White \"A\"]\n\n1. e4 e5 1-0\n\n[White \"B\"]\n\n1. d4 d5 0-1\n");
	EXPECT_EQ(g.white, "A");
	EXPECT_EQ(g.result, "1-0");
	EXPECT_EQ(g.sans, (vector<string>{ "e4", "e5" }));
	EXPECT_EQ(g.error, "");
}

TEST(TestBenchReview, DropsForBothSides) {
	GameReview r;
	r.game = parse_pgn("1. e4 e5 2. Nf3 Nc6 3. Bb5 a6");
	r.points = { { true, { 30, 0 }, "e4" }, { true, { 20, 0 }, "c5" }, { true, { 60, 0 }, "f4" }, { true, { 0, 0 }, "Nf6" },
		{ true, { 1500, 0 }, "d4" }, { true, { 1200, 0 }, "d5" }, { true, { 0, 5 }, "Bxc6" } };
	const vector<GameReview::Drop> d = r.drops();
	ASSERT_EQ(d.size(), 3u); // +15 to +12 is not a mistake, nor +12 to a mate
	EXPECT_EQ(d[0].move, "e5");
	EXPECT_EQ(d[0].best, "c5");
	EXPECT_NEAR(d[0].loss, 0.40, 1e-9);
	EXPECT_EQ(r.move_number(d[0].ply), "1...");
	EXPECT_EQ(d[1].move, "Nf3");
	EXPECT_EQ(r.move_number(d[1].ply), "2.");
	EXPECT_NEAR(d[2].loss, 10.0, 1e-9);
	r.points[2].best = "Nf3"; // the move played is the best one: the value changed with the depth, not with the move
	EXPECT_EQ(r.drops().size(), 2u);
}

TEST(TestBenchMatch, ScoreEloAndPgn) {
	MatchRun m;
	m.opponent = "old";
	double elo = 0.0, margin = 0.0;
	EXPECT_FALSE(m.elo(elo, margin));
	m.played = { { true, "1-0", "mate", { "e4", "e5" } }, { false, "1-0", "time", {} }, { false, "0-1", "mate", {} }, { true, "1/2-1/2", "draw", {} } };
	EXPECT_EQ(m.won(), 2);
	EXPECT_EQ(m.drawn(), 1);
	EXPECT_EQ(m.lost(), 1);
	EXPECT_DOUBLE_EQ(m.score(), 0.625);
	ASSERT_TRUE(m.elo(elo, margin));
	EXPECT_NEAR(elo, 88.7, 0.1);
	EXPECT_GT(margin, 100.0);
	const PgnGame g = parse_pgn(m.pgn(m.played[0]));
	EXPECT_EQ(g.black, "old");
	EXPECT_EQ(g.sans, (vector<string>{ "e4", "e5" }));
	EXPECT_EQ(g.result, "1-0");
}

TEST_F(TestBenchFiles, AddedPositionsAndIterationsAreKept) {
	const string fen = "4k3/8/8/8/8/8/4P3/4K3 w - - 0 1";
	{
		TestBench bench;
		bench.load();
		ASSERT_EQ(bench.positions.size(), 13u);
		EXPECT_TRUE(bench.add_position(fen));
		EXPECT_FALSE(bench.add_position(fen));
		EXPECT_EQ(bench.selected, 13);
		bench.set_iterations(2, 100000);
	}
	TestBench bench;
	bench.load();
	ASSERT_EQ(bench.positions.size(), 14u);
	EXPECT_EQ(bench.positions[13].fen, fen);
	EXPECT_TRUE(bench.positions[13].added);
	EXPECT_EQ(bench.positions[2].iterations, 100000);
	EXPECT_EQ(bench.positions[1].iterations, 20000);
	bench.remove_added(2); // of the list: stays
	EXPECT_EQ(bench.positions.size(), 14u);
	bench.remove_added(13);
	EXPECT_EQ(bench.positions.size(), 13u);
}

TEST_F(TestBenchFiles, CheckAllGoesThroughTheList) {
	TestBench bench;
	bench.load();
	no_job(bench);
	bench.check_all();
	ASSERT_EQ(bench.running_position(), 0);
	EXPECT_EQ(bench.queued(), 12);
	EXPECT_FALSE(bench.start_puzzles()); // one job at a time
	bench.on_line("text of the engine");
	bench.on_line("@step 10000 +12 Kg3");
	bench.on_line("@step 20000 +486 Kh5");
	bench.on_line("@move Kh5 +486 19000");
	bench.on_line("@mate 300 #+21 Kh5");
	EXPECT_EQ(bench.positions[0].mates.size(), 1u);
	EXPECT_EQ(bench.positions[0].curve.size(), 2u);
	wait_end(bench, 60);
	EXPECT_EQ(bench.job(), Job::none);
	EXPECT_EQ(bench.positions[0].verdict, Verdict::pass);
	EXPECT_EQ(bench.positions[1].verdict, Verdict::fail); // its job gave nothing
	EXPECT_TRUE(bench.positions[12].crashed);
}

TEST_F(TestBenchFiles, StopLeavesNoVerdict) {
	TestBench bench;
	bench.load();
	no_job(bench);
	bench.check_all();
	bench.on_line("@step 500 +12 Kg3");
	bench.stop();
	EXPECT_EQ(bench.job(), Job::none);
	EXPECT_EQ(bench.queued(), 0);
	EXPECT_EQ(bench.positions[0].verdict, Verdict::none);
}

TEST_F(TestBenchFiles, CheckAllForgetsTheFormerResults) {
	TestBench bench;
	bench.load();
	no_job(bench);
	TestPosition& p = bench.positions[5];
	p.done = p.full = p.iterations;
	p.crashed = true;
	p.mates = { { 100, { 0, 4 }, "Ka2" } };
	bench.check_all();
	bench.stop(); // before position 5
	EXPECT_EQ(p.done, 0);
	EXPECT_EQ(p.full, 0);
	EXPECT_FALSE(p.crashed);
	EXPECT_TRUE(p.mates.empty());
}

TEST_F(TestBenchFiles, PuzzlesAgainstTheLastVersion) {
	fs::create_directories("tests");
	std::ofstream("tests/lichess_5000.txt") << "# list\n8/8/8/8/8/8/8/K1k5 w - - 0 1|Ka2|a_r1000\n8/8/8/8/8/8/8/K1k5 w - - 0 1|Ka2|b_r1600\n8/8/8/8/8/8/8/K1k5 w - - 0 1|Ka2|c_r2500\n";
	std::ofstream("tests/lichess_5000_ref.txt") << "old\n010\n";
	TestBench bench;
	no_job(bench);
	ASSERT_TRUE(bench.start_puzzles());
	bench.on_line("@puzzle 2 1 Ka2");
	bench.on_line("@puzzle 0 0 Kb2");
	bench.on_line("@puzzle 0 1 Ka2"); // twice: the first one stays
	bench.on_line("@puzzle 99 1 Ka2");
	EXPECT_EQ(bench.puzzles.played, 2);
	EXPECT_EQ(bench.puzzles.solved, 1);
	EXPECT_EQ(bench.puzzles.against_reference(), 1);
	EXPECT_EQ(bench.puzzles.missed, vector<int>{ 0 });
	EXPECT_EQ(bench.puzzles.bands().front().played, 1);
	EXPECT_EQ(bench.puzzles.bands().back().solved, 1);
	EXPECT_NE(bench.puzzles.report().find("Against old, same puzzles: +1 (1 more, 0 lost)"), string::npos);
	bench.stop();
}

TEST_F(TestBenchFiles, ReviewAndMatchLines) {
	fs::create_directories("engines");
	std::ofstream("engines/old.exe") << "x";
	std::ofstream("engines/Stockfish_19.exe") << "x";
	std::ofstream("engines/readme.txt") << "x";
	TestBench bench;
	no_job(bench);
	EXPECT_FALSE(bench.start_review("not a game"));
	ASSERT_TRUE(bench.start_review("1. e4 e5"));
	EXPECT_NE(bench.stockfish(), "");
	EXPECT_EQ(bench.engines.size(), 1u);
	bench.on_line("@judge Stockfish");
	bench.on_line("@pos 0 +30 e4");
	bench.on_line("@pos 7 +30 e4");
	EXPECT_EQ(bench.review.judge, "Stockfish");
	EXPECT_EQ(bench.review.known, 1);
	bench.stop();
	ASSERT_TRUE(bench.start_match());
	EXPECT_EQ(bench.match.opponent, "old");
	bench.on_line("@ply 1 12");
	bench.on_line("@game 1 1-0 mate | e4 e5 Qh5");
	EXPECT_EQ(bench.match.current_ply, 12);
	EXPECT_EQ(bench.match.won(), 1);
	EXPECT_EQ(bench.match.played[0].sans.size(), 3u);
	wait_end(bench, 10);
	EXPECT_NE(bench.match.error, ""); // ended before the last game
}

// Only the version of stockfish.txt, wherever it is; never another one
TEST_F(TestBenchFiles, ReferenceEngineIsTheVersionOfTheFile) {
	const auto reference = [](const string& path) { std::ofstream("resources/tests/stockfish.txt") << "# text\nversion = 19\npath = " << path << "\n"; };
	fs::create_directories("engines");
	std::ofstream("engines/stockfish-17.exe") << "x";
	std::ofstream("sf.exe") << "x";
	TestBench bench;
	reference("not/there.exe");
	bench.refresh_engines();
	EXPECT_EQ(bench.stockfish(), "");
	EXPECT_EQ(bench.stockfish_name(), "Stockfish 19");
	EXPECT_TRUE(bench.engines.empty()); // the other version is not an opponent either
	std::ofstream("engines/stockfish-19.exe") << "x";
	bench.refresh_engines();
	EXPECT_NE(bench.stockfish().find("stockfish-19.exe"), string::npos);
	reference("sf.exe");
	bench.refresh_engines();
	EXPECT_EQ(bench.stockfish(), "sf.exe");
}

// The real program, hidden, as the tab starts it
class TestBenchJob : public TestBenchFiles {
protected:
	string program = (fs::path(own_exe_path()).parent_path() / "opti_chess.exe").string();
};

TEST_F(TestBenchJob, PositionIsSolved) {
	ASSERT_TRUE(fs::exists(program));
	TestBench bench;
	bench.program = program;
	bench.load();
	bench.set_iterations(0, 5000);
	bench.check(0);
	wait_end(bench, 60);
	const TestPosition& p = bench.positions[0];
	EXPECT_EQ(p.done, 5000);
	EXPECT_EQ(p.curve.size(), 50u);
	EXPECT_EQ(p.curve.back().best, "Kh5");
	EXPECT_EQ(p.verdict, Verdict::pass);
	EXPECT_FALSE(p.crashed);
	EXPECT_EQ(p.moves.size(), 3u);
}

TEST_F(TestBenchJob, ReviewWithoutStockfish) {
	TestBench bench;
	bench.program = program;
	ASSERT_TRUE(bench.start_review("1. f3 e5 2. g4 Qh4#"));
	wait_end(bench, 60);
	EXPECT_EQ(bench.review.judge, "GrogrosZero");
	ASSERT_EQ(bench.review.known, 5);
	EXPECT_EQ(bench.review.points[4].score.mate, -1);
	const vector<GameReview::Drop> drops = bench.review.drops();
	ASSERT_FALSE(drops.empty());
	EXPECT_EQ(drops.back().move, "g4");
	EXPECT_EQ(drops.back().after.mate, -1);
}

TEST_F(TestBenchJob, StopEndsTheProcess) {
	TestBench bench;
	bench.program = program;
	bench.load();
	bench.set_iterations(6, 100000);
	bench.check(6);
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	const auto t0 = std::chrono::steady_clock::now();
	bench.stop();
	EXPECT_LT(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), 5.0);
	EXPECT_EQ(bench.job(), Job::none);
}
