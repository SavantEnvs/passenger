// App-local config (Passengerfile.json) via parseAppLocalConfigFile(appRoot), which
// reads the file with readAll() and parses it with the vendored jsoncpp. The input is
// written to <scratch dir>/Passengerfile.json.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <unistd.h>
#include <oxt/initialize.hpp>
#include <AppLocalConfigFileUtils.h>

using namespace Passenger;
using namespace std;

static string appRoot;
static string filePath;

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
	oxt::initialize();
	const char *tmp = getenv("TMPDIR");
	string templ = string(tmp && *tmp ? tmp : "/tmp") + "/passenger-app-XXXXXX";
	char *buf = strdup(templ.c_str());
	if (mkdtemp(buf) == NULL) {
		abort();
	}
	appRoot = buf;
	free(buf);
	filePath = appRoot + "/Passengerfile.json";
	return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	FILE *f = fopen(filePath.c_str(), "wb");
	if (f == NULL) {
		abort();
	}
	fwrite(data, 1, size, f);
	fclose(f);
	try {
		AppLocalConfig c = parseAppLocalConfigFile(appRoot);
		(void) c.appSupportsKuriaProtocol;
	} catch (const std::exception &) {
	} catch (const oxt::tracable_exception &) {
	}
	// Also exercise the reader's error formatting and the writer on the raw bytes.
	Json::Reader reader;
	Json::Value doc;
	string s((const char *) data, size);
	if (reader.parse(s, doc)) {
		(void) doc.toStyledString();
	} else {
		(void) reader.getFormattedErrorMessages();
	}
	return 0;
}
