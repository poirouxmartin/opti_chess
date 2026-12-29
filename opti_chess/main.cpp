#include "main_gui.h"

// GUI entry point. Headless use (perft, bench, UCI): opti_chess_cli (cli.cpp).
int main(int argc, char** argv) {
	// Hidden copy of the program started by the Tests tab
	if (argc > 1 && string(argv[1]) == "--job") return run_test_job(vector<string>(argv + 2, argv + argc));
	main_ui();
}
