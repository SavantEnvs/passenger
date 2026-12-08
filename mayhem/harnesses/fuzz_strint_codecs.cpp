// String/integer codecs from StrIntTools/StrIntUtils + the vendored modp base64, which the
// agent applies to request paths, header values and config strings: urldecode, escapeHTML,
// cEscapeString, split, decimal/hex/base-36 integer parsing and base64 decode/encode.
// Byte 0 selects the codec; the rest is the string.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <oxt/initialize.hpp>
#include <StrIntTools/StrIntUtils.h>
#include <modp_b64.h>
#include <oxt/tracable_exception.hpp>

using namespace Passenger;
using namespace std;

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
	oxt::initialize();
	return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	if (size < 1) {
		return -1;
	}
	uint8_t sel = data[0];
	StaticString s((const char *) data + 1, size - 1);
	try {
		switch (sel % 8) {
		case 0:
			(void) urldecode(s);
			break;
		case 1:
			(void) escapeHTML(s);
			break;
		case 2:
			(void) cEscapeString(s);
			break;
		case 3: {
			vector<string> out;
			split(s, (char) (sel >> 3) == 0 ? ',' : ':', out);
			vector<StaticString> out2;
			splitIncludeSep(s, '/', out2);
			break;
		}
		case 4:
			(void) stringToULL(s);
			(void) stringToLL(s);
			(void) stringToInt(s);
			break;
		case 5:
			(void) hexToULL(s);
			(void) hexatriToULL(s);
			(void) hexToUint(s);
			break;
		case 6: {
			string decoded = modp::b64_decode(s.data(), s.size());
			string reencoded = modp::b64_encode(decoded);
			(void) reencoded;
			break;
		}
		case 7:
			(void) replaceAll(s, P_STATIC_STRING("{{"), P_STATIC_STRING("}}"));
			(void) toHex(s);
			break;
		}
	} catch (const std::exception &) {
	} catch (const oxt::tracable_exception &) {
	}
	return 0;
}
