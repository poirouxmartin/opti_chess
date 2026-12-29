#pragma once

// A hidden child process with its input and output piped (Windows). No windows.h here: it clashes with raylib.
//  - The child and everything it starts die with this object, with kill(), or with this program.
// Used by the Tests tab (test_bench.h) to run its jobs, and by the matches to drive another UCI engine.

#include <memory>
#include <string>
#include <vector>

struct ChildProcessImpl;

class ChildProcess {
public:
	ChildProcess();
	~ChildProcess();
	ChildProcess(const ChildProcess&) = delete;
	ChildProcess& operator=(const ChildProcess&) = delete;

	// args[0]: path of the program. A child still running is killed first
	bool start(const std::vector<std::string>& args);
	bool running() const;
	void kill();

	bool write_line(const std::string& line);
	// Whole lines received since the last call, without waiting
	std::vector<std::string> read_lines();
	// Waits for a line that starts with `prefix`; false when the time is over or the child has ended
	bool wait_line(const std::string& prefix, std::string& line, int timeout_ms);

private:
	std::unique_ptr<ChildProcessImpl> _impl;
};

// Path of this program
std::string own_exe_path();
