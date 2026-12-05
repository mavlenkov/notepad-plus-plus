// Test receiver for the Run feature: records its argv exactly as received,
// one invocation per atomic file replacement, so the probe can verify that
// no shell anywhere reinterpreted the arguments.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

int main(int argc, char **argv)
{
	const char *out = getenv("RECEIVER_OUT");
	if (!out || !*out)
		return 2;
	char tmp[4096];
	snprintf(tmp, sizeof tmp, "%s.tmp", out);
	FILE *file = fopen(tmp, "wb");
	if (!file)
		return 3;
	fprintf(file, "argc %d\n", argc);
	fprintf(file, "argv0 %zu %s\n", strlen(argv[0]), argv[0]);
	char cwd[4096];
	if (getcwd(cwd, sizeof cwd))
		fprintf(file, "cwd %zu %s\n", strlen(cwd), cwd);
	for (int i = 1; i < argc; ++i)
		fprintf(file, "arg %zu %s\n", strlen(argv[i]), argv[i]);
	if (fclose(file) != 0)
		return 4;
	if (rename(tmp, out) != 0)
		return 5;
	// Invocation counting for exact-once verification: one appended line per
	// execution. The atomic replacement above cannot detect a double run —
	// the second overwrite leaves no trace — while this append log keeps a
	// faithful count of every invocation.
	const char *log = getenv("RECEIVER_LOG");
	if (log && *log)
	{
		FILE *counting = fopen(log, "ab");
		if (counting)
		{
			fprintf(counting, "invocation argc %d\n", argc);
			fclose(counting);
		}
	}
	return 0;
}
