// Socket address and file-mode parsers that read operator/config strings:
// IOTools/IOUtils getSocketAddressType, parseUnixSocketAddress, parseTcpSocketAddress,
// isLocalSocketAddress (e.g. "tcp://127.0.0.1:3000", "unix:/path") and Utils parseModeString
// ("u=rwx,g=rx,o="). Invalid input throws ArgumentException/InvalidModeStringException.
#include <cstddef>
#include <cstdint>
#include <string>
#include <oxt/initialize.hpp>
#include <IOTools/IOUtils.h>
#include <Utils.h>
#include <Exceptions.h>

using namespace Passenger;
using namespace std;

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
	oxt::initialize();
	return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	StaticString s((const char *) data, size);
	try {
		switch (getSocketAddressType(s)) {
		case SAT_UNIX:
			(void) parseUnixSocketAddress(s);
			break;
		case SAT_TCP: {
			string host;
			unsigned short port;
			parseTcpSocketAddress(s, host, port);
			(void) isLocalSocketAddress(s);
			break;
		}
		default:
			break;
		}
	} catch (const std::exception &) {
	} catch (const oxt::tracable_exception &) {
	}
	try {
		(void) parseModeString(s);
	} catch (const std::exception &) {
	} catch (const oxt::tracable_exception &) {
	}
	return 0;
}
