// Cookie header lookup (ServerKit/CookieUtils.h findCookie) over a multi-part LString, the
// way the HTTP server stores a Cookie header that arrived split across socket reads.
// Input layout: byte 0 = cookie-name length N, then N name bytes, then the header value.
// Byte 1 picks the split points of the header into parts.
#include <cstddef>
#include <cstdint>
#include <ServerKit/CookieUtils.h>

using namespace Passenger;
using namespace Passenger::ServerKit;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	if (size < 2) {
		return -1;
	}
	size_t nameLen = data[0] % 32;
	unsigned int split = data[1];
	data += 2;
	size -= 2;
	if (nameLen > size) {
		nameLen = size;
	}
	psg_pool_t *pool = psg_create_pool(PSG_DEFAULT_POOL_SIZE);
	LString name, header;
	psg_lstr_init(&name);
	psg_lstr_init(&header);
	if (nameLen > 0) {
		psg_lstr_append(&name, pool, (const char *) data, nameLen);
	}
	const char *p = (const char *) data + nameLen;
	size_t rest = size - nameLen;
	// Append the header in chunks so findCookie walks part boundaries.
	size_t chunk = (split % 7) + 1;
	while (rest > 0) {
		size_t n = rest < chunk ? rest : chunk;
		psg_lstr_append(&header, pool, p, n);
		p += n;
		rest -= n;
		chunk = ((chunk * 3 + split) % 11) + 1;
	}
	LString *result = findCookie(pool, &header, &name);
	if (result != NULL) {
		LString *flat = psg_lstr_null_terminate(result, pool);
		(void) flat;
		psg_lstr_deinit(result);
	}
	psg_lstr_deinit(&name);
	psg_lstr_deinit(&header);
	psg_destroy_pool(pool);
	return 0;
}
