#include "child_process.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <deque>

struct ChildProcessImpl {
	HANDLE in = nullptr, out = nullptr, job = nullptr, process = nullptr;
	std::string partial;           // last line, not ended yet
	std::deque<std::string> lines; // received, not read yet

	~ChildProcessImpl() {
		if (job) {
			TerminateJobObject(job, 1);
			CloseHandle(job);
		}
		if (process) {
			WaitForSingleObject(process, 2000);
			CloseHandle(process);
		}
		if (in) CloseHandle(in);
		if (out) CloseHandle(out);
	}

	bool alive() const { return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT; }

	void receive() {
		DWORD available = 0;
		while (PeekNamedPipe(out, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
			char buffer[4096];
			DWORD got = 0;
			if (!ReadFile(out, buffer, (std::min)(available, (DWORD)sizeof(buffer)), &got, nullptr) || got == 0) return;
			for (DWORD i = 0; i < got; i++) {
				if (buffer[i] == '\n') {
					lines.push_back(std::move(partial));
					partial.clear();
				}
				else if (buffer[i] != '\r') partial += buffer[i];
			}
		}
	}
};

ChildProcess::ChildProcess() = default;
ChildProcess::~ChildProcess() = default;

bool ChildProcess::start(const std::vector<std::string>& args) {
	_impl.reset();
	auto impl = std::make_unique<ChildProcessImpl>();
	SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
	HANDLE child_in = nullptr, child_out = nullptr;
	if (!CreatePipe(&impl->out, &child_out, &sa, 0)) return false;
	if (!CreatePipe(&child_in, &impl->in, &sa, 0)) {
		CloseHandle(child_out);
		return false;
	}
	SetHandleInformation(impl->out, HANDLE_FLAG_INHERIT, 0);
	SetHandleInformation(impl->in, HANDLE_FLAG_INHERIT, 0);

	// Everything in the job ends when its handle is closed, even if this program crashes
	impl->job = CreateJobObjectA(nullptr, nullptr);
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
	limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	SetInformationJobObject(impl->job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));

	std::string command;
	for (const std::string& arg : args) command += (command.empty() ? "\"" : " \"") + arg + "\"";
	STARTUPINFOA si = {};
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdInput = child_in;
	si.hStdOutput = child_out;
	si.hStdError = child_out;
	PROCESS_INFORMATION pi = {};
	const BOOL ok = CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi);
	CloseHandle(child_in);
	CloseHandle(child_out);
	if (!ok) return false;
	AssignProcessToJobObject(impl->job, pi.hProcess);
	ResumeThread(pi.hThread);
	CloseHandle(pi.hThread);
	impl->process = pi.hProcess;
	_impl = std::move(impl);
	return true;
}

bool ChildProcess::running() const { return _impl && _impl->alive(); }

void ChildProcess::kill() { _impl.reset(); }

bool ChildProcess::write_line(const std::string& line) {
	if (!running()) return false;
	const std::string data = line + "\n";
	DWORD written = 0;
	return WriteFile(_impl->in, data.c_str(), (DWORD)data.size(), &written, nullptr) && written == data.size();
}

std::vector<std::string> ChildProcess::read_lines() {
	std::vector<std::string> result;
	if (!_impl) return result;
	_impl->receive();
	result.assign(_impl->lines.begin(), _impl->lines.end());
	_impl->lines.clear();
	return result;
}

bool ChildProcess::wait_line(const std::string& prefix, std::string& line, const int timeout_ms) {
	if (!_impl) return false;
	const ULONGLONG start = GetTickCount64();
	while (true) {
		const bool alive = _impl->alive(); // before reading: what a child wrote before its end is not lost
		_impl->receive();
		while (!_impl->lines.empty()) {
			line = std::move(_impl->lines.front());
			_impl->lines.pop_front();
			if (line.rfind(prefix, 0) == 0) return true;
		}
		if (!alive || GetTickCount64() - start >= (ULONGLONG)timeout_ms) return false;
		Sleep(1);
	}
}

std::string own_exe_path() {
	char path[1024];
	const DWORD n = GetModuleFileNameA(nullptr, path, sizeof(path));
	return std::string(path, n);
}

#else

struct ChildProcessImpl {};
ChildProcess::ChildProcess() = default;
ChildProcess::~ChildProcess() = default;
bool ChildProcess::start(const std::vector<std::string>&) { return false; }
bool ChildProcess::running() const { return false; }
void ChildProcess::kill() {}
bool ChildProcess::write_line(const std::string&) { return false; }
std::vector<std::string> ChildProcess::read_lines() { return {}; }
bool ChildProcess::wait_line(const std::string&, std::string&, int) { return false; }
std::string own_exe_path() { return ""; }

#endif
