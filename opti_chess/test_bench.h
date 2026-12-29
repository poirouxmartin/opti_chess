#pragma once

// Tests tab of the GUI, without its drawing (gui_tests_tab.cpp): the test positions and what is expected of
// them, the Lichess puzzles, the replay of a game and the matches against earlier versions.
//  - Every computation is a job: this same program started again, hidden, as "opti_chess --job <kind> ..."
//    (run_test_job, test_jobs.cpp). It prints one "@..." line per result, TestBench::on_line reads them. The
//    analysis on the board goes on meanwhile, the memory is given back at the end, and Stop ends the process.
//  - One job at a time; "Check all" queues the positions.
//  - Values are White's, in centipawns, like everywhere in the GUI.
//  - Files: resources/tests/positions.txt (the list, format explained inside), resources/tests/stockfish.txt (version
//    and path of the reference engine), data/test_positions.txt (positions
//    added by the user), data/test_iterations.txt (iterations chosen per position), tests/lichess_5000.txt and
//    tests/lichess_5000_ref.txt (puzzles, results of the last version), engines/ (earlier versions and Stockfish).
// See also: child_process.h, docs/TESTS-TAB.md.

#include <chrono>
#include <deque>
#include <string>
#include <utility>
#include <vector>
#include "board.h"
#include "child_process.h"

// A value, or a mate: "+486", "-24", "#+21" (White mates in 21), "#-4"
struct Score {
	int cp = 0;
	int mate = 0; // moves, White's sign; 0: none
	bool operator==(const Score&) const = default;
};
string score_token(const Score& s);
Score parse_score(const string& token);
// Pawns, a mate counting for more than any value
double score_pawns(const Score& s);

struct MoveScore { string san; Score score; int visits = 0; };
struct CurvePoint { int x = 0; Score score; string best; };

// open: nothing to compare with, or not decided yet
enum class Verdict { none, pass, fail, open };

struct TestPosition {
	string section, name, title, fen, expected;
	vector<MoveScore> stockfish; // best first
	bool added = false;          // by the user
	int iterations = 20000;

	// Last result
	Verdict verdict = Verdict::none;
	vector<CurvePoint> curve;
	vector<MoveScore> moves; // most explored first
	vector<CurvePoint> mates; // first time each move was shown as a mate given by the side to move
	int done = 0;            // iterations of that result
	bool crashed = false;    // the job ended before its last iteration
	int full = 0;            // iteration where the memory was full, 0: never
	double seconds = 0.0;
	const MoveScore* reference(const string& san) const;
	void clear_result();
};

inline constexpr int TEST_ITERATIONS[3] = { 5000, 20000, 100000 };

vector<TestPosition> parse_positions(const string& text);
string position_line(const TestPosition& p);

// One condition of `expected`, and whether the result meets it
struct Condition { string text; Verdict verdict = Verdict::none; };
vector<Condition> check_conditions(const TestPosition& p);
Verdict check_position(const TestPosition& p);
// "known failure: ..." in `expected`: judged like the others, only shown as already known
bool known_failure(const TestPosition& p);
// "at least +4.00", for the title of the curve and its line; false when there is no such bound
bool expected_bound(const TestPosition& p, string& label, double& pawns);
string bug_report(const TestPosition& p);

struct LichessPuzzle { string fen, san; int rating = 0; };
vector<LichessPuzzle> load_puzzles(const string& path);
inline constexpr int PUZZLE_ITERATIONS = 500; // the reference of docs/RELEASE.md

struct PuzzleRun {
	vector<LichessPuzzle> puzzles;
	string reference_name;    // version of the reference
	string reference;         // '1' solved, '0' missed, in the order of the file
	vector<char> results;     // same, '?' not played yet
	vector<string> chosen;
	vector<int> missed;       // indices, last one first
	int played = 0, solved = 0;
	std::chrono::steady_clock::time_point started;
	double seconds = 0.0;
	int against_reference() const; // solved minus those of the reference on the same puzzles
	struct Band { const char* label; int from, to, played, solved; };
	vector<Band> bands() const;
	string report() const;
};

// Main line of a PGN: headers, comments, variations and the numbers of the moves are left aside
struct PgnGame {
	string white, black, result, fen;
	vector<Move> moves;
	vector<string> sans;
	vector<string> fens; // before each move, then the last position
	string error;        // first move that cannot be played ("" if none)
};
PgnGame parse_pgn(const string& pgn);
// Legal move written `san`, null move if none. Check and mate signs, "=", "x" and "!?" do not matter
Move san_to_move(Board& b, const string& san);
// Board::move_label without the result it adds to a mate
string san_of(Board& b, const Move& m);

inline constexpr int REVIEW_ITERATIONS = 4000; // per position, when Stockfish is not there
inline constexpr double REVIEW_DROP = 0.40;    // pawns, as in docs/FINE70-CLOCK-2912.md

struct GameReview {
	PgnGame game;
	string judge; // who gives the values
	struct Point { bool known = false; Score score; string best; };
	vector<Point> points; // one per position
	int known = 0;
	struct Drop { int ply; string move, best; Score before, after; double loss; };
	vector<Drop> drops() const; // in the order of the game
	string move_number(int ply) const; // "23." or "23..."
	string report() const;
};

struct MatchRun {
	string opponent; // file name
	int games = 10;
	struct Game { bool new_is_white; string result, reason; vector<string> sans; };
	vector<Game> played;
	int current_game = 0, current_ply = 0;
	string error;
	int won() const, drawn() const, lost() const; // seen from the current version
	double score() const;
	// Elo difference and half of its 95 % interval; false when there are too few games or only one result
	bool elo(double& difference, double& margin) const;
	string pgn(const Game& g) const;
	string report() const;
};
inline constexpr int MATCH_BASE_MS = 10000, MATCH_INCREMENT_MS = 100;
inline constexpr int MATCH_GAMES[3] = { 10, 20, 50 };

class TestBench {
public:
	enum class Job { none, position, puzzles, review, match };

	vector<TestPosition> positions;
	int selected = 0;
	PuzzleRun puzzles;
	GameReview review;
	MatchRun match;
	vector<string> engines; // files of engines/, without Stockfish
	int engine = 0, games = MATCH_GAMES[0];
	string program = own_exe_path(); // what runs the jobs

	// Reads the lists; once is enough
	void load();
	void refresh_engines();
	string stockfish() const { return _stockfish; } // "" when it is not there
	string stockfish_name() const { return _stockfish_version.empty() ? "Stockfish" : "Stockfish " + _stockfish_version; }

	Job job() const { return _job; }
	int running_position() const { return _job == Job::position ? _position : -1; }
	int queued() const { return (int)_queue.size(); }

	void check(int index);
	void check_all();
	bool start_puzzles();
	bool start_review(const string& pgn);
	bool start_match();
	void stop();
	// Reads what the job has printed; to call once per frame
	void poll();
	void on_line(const string& line);

	void set_iterations(int index, int iterations);
	// Adds a position to the list and to the user's file; false when it is already there
	bool add_position(const string& fen);
	void remove_added(int index);

private:
	Job _job = Job::none;
	int _position = -1;
	std::deque<int> _queue;
	std::chrono::steady_clock::time_point _started;
	ChildProcess _process;
	string _stockfish, _stockfish_version; // path; version of resources/tests/stockfish.txt
	bool _loaded = false;

	bool launch(Job job, const vector<string>& args);
	void next_in_queue();
	void finish();
	void save_added() const;
	void save_iterations() const;
};

// `relative` from the working directory, or from one of its parents; "" if none
string find_upwards(const string& relative);

// Child side: runs one job and prints its results (test_jobs.cpp). args: what follows "--job"
int run_test_job(const vector<string>& args);
