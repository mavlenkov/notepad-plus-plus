// Standalone controlled write-failure injector (no Qt dependency).
// LD_PRELOAD it next to the scenario probe. When NPP_FAULT_DIR/NPP_FAULT_BASE/
// NPP_FAULT_AFTER are set, writes to the QSaveFile staging file inside the
// target directory first fill up to AFTER bytes (a realistic short write),
// then fail exactly once with ENOSPC; the injector then disarms so the user's
// retry succeeds. The probe reads fault state through NPP_FAULT_STATE_FILE
// or the exported fault_fired_flag().
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <unordered_map>
#include <string>

// ---- controlled write failure injection ------------------------------------
using WriteFn = ssize_t (*)(int, const void *, size_t);
WriteFn real_write = nullptr;
bool fault_checked_env = false;
bool fault_armed = false;
bool fault_fired = false;
size_t fault_after = 0;
std::string fault_dir;
std::string fault_base;
std::unordered_map<int, size_t> fault_written;
std::unordered_map<int, bool> fd_matches;

void fault_env()
{
	if (fault_checked_env)
		return;
	fault_checked_env = true;
	const char *dir = getenv("NPP_FAULT_DIR");
	const char *base = getenv("NPP_FAULT_BASE");
	const char *after = getenv("NPP_FAULT_AFTER");
	if (!dir || !base || !after || !*dir || !*base || !*after)
		return;
	fault_dir = dir;
	fault_base = base;
	fault_after = strtoull(after, nullptr, 10);
	fault_armed = true;
}

bool target_fd(int fd)
{
	auto known = fd_matches.find(fd);
	if (known != fd_matches.end())
		return known->second;
	char link[64];
	snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
	char resolved[4096];
	const auto length = readlink(link, resolved, sizeof resolved - 1);
	bool match = false;
	if (length > 0)
	{
		resolved[length] = 0;
		const std::string path(resolved);
		// QSaveFile stages the output next to the target under a generated name
		// (#NNNNNN on this Qt). Anything written directly inside the target
		// directory that is not the target file itself is the staging file;
		// session backups live in deeper subdirectories and never match.
		if (path.compare(0, fault_dir.size(), fault_dir) == 0)
		{
			const auto tail = path.substr(fault_dir.size());
			match = tail.find('/') == std::string::npos
				&& tail.compare(0, fault_base.size(), fault_base) != 0;
		}
	}
	fd_matches[fd] = match;
	return match;
}

extern "C" ssize_t write(int fd, const void *buffer, size_t count)
{
	if (!real_write)
		real_write = (WriteFn)dlsym(RTLD_NEXT, "write");
	fault_env();
	if (fault_armed && !fault_fired && target_fd(fd))
	{
		auto &written = fault_written[fd];
		if (written >= fault_after)
		{
			// The staging file already holds fault_after bytes: the next write
			// fails exactly once, like a real full device, then the injector
			// disarms so the user retry succeeds.
			fault_fired = true;
			fault_armed = false;
			errno = ENOSPC;
			return -1;
		}
		if (written + count > fault_after)
		{
			// Partial write up to the threshold first — a real device fills up
			// mid-write, it does not reject the very first byte.
			const auto room = fault_after - written;
			const auto result = real_write(fd, buffer, room);
			if (result > 0)
				written += static_cast<size_t>(result);
			return result;
		}
		const auto result = real_write(fd, buffer, count);
		if (result > 0)
			written += static_cast<size_t>(result);
		return result;
	}
	return real_write(fd, buffer, count);
}


extern "C" int fault_fired_flag()
{
	return fault_fired ? 1 : 0;
}
