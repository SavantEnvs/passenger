// INI file lexer/parser (Utils/IniFile.h), used by ResourceLocator for locations.ini.
// The input is written to a temp file and opened with IniFile(path), the public API.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <unistd.h>
#include <Utils/IniFile.h>

using namespace Passenger;
using namespace std;

static string tmpPath;

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
	const char *tmp = getenv("TMPDIR");
	string templ = string(tmp && *tmp ? tmp : "/tmp") + "/passenger-ini-XXXXXX";
	char *buf = strdup(templ.c_str());
	int fd = mkstemp(buf);
	if (fd == -1) {
		abort();
	}
	close(fd);
	tmpPath = buf;
	free(buf);
	return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	FILE *f = fopen(tmpPath.c_str(), "wb");
	if (f == NULL) {
		abort();
	}
	fwrite(data, 1, size, f);
	fclose(f);
	try {
		IniFile ini(tmpPath);
		if (ini.hasSection("locations")) {
			IniFileSectionPtr s = ini.section("locations");
			(void) s->get("packaging_method");
			(void) s->hasKey("bin_dir");
		}
	} catch (const std::exception &) {
	}
	return 0;
}
