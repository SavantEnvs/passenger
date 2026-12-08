// HTTP Date/Expires header parser (IMF-fixdate), as used by the turbocache when the
// app's response carries Date/Expires/Last-Modified headers.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <StrIntTools/DateParsing.h>

using namespace Passenger;

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
	setenv("TZ", "UTC", 1);
	tzset();
	return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	struct tm tm;
	int zone = 0;
	memset(&tm, 0, sizeof(tm));
	const char *begin = (const char *) data;
	if (parseImfFixdate(begin, begin + size, tm, zone)) {
		(void) parsedDateToTimestamp(tm, zone);
	}
	return 0;
}
