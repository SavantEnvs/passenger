// Chunked transfer-encoding body parser (ServerKit/HttpChunkedBodyParser.h), used by
// HttpServer for "Transfer-Encoding: chunked" request bodies and by the Core controller for
// chunked app responses. Byte 0 picks the read size; the body is fed in socket-sized mbufs
// until the parser reports END or ERROR, the way HttpServer::processChunkedBody() does.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <oxt/initialize.hpp>
// HttpChunkedBodyParser.h relies on its includer (HttpServer.h) for these.
#include <StaticString.h>
#include <MemoryKit/mbuf.h>
#include <LoggingKit/LoggingKit.h>
#include <ServerKit/Errors.h>
#include <ServerKit/HttpChunkedBodyParser.h>

using namespace Passenger;
using namespace Passenger::ServerKit;
using namespace Passenger::MemoryKit;

static struct mbuf_pool pool;

static unsigned int formatPrefix(char *buf, unsigned int bufsize, void *) {
	return snprintf(buf, bufsize, "[fuzz] ChunkedBodyParser: ");
}

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
	oxt::initialize();
	memset(&pool, 0, sizeof(pool));
	pool.mbuf_block_chunk_size = 4096; // ServerKit::Schema default
	mbuf_pool_init(&pool);
	return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	if (size < 1) {
		return -1;
	}
	size_t chunk = (data[0] & 0x7f) + 1;
	bool outputDataEvents = (data[0] & 0x80) == 0;
	data++;
	size--;

	HttpChunkedBodyParserState state;
	HttpChunkedBodyParser parser(&state, formatPrefix, NULL);
	parser.initialize();

	size_t pos = 0;
	size_t bodyBytes = 0;
	bool done = false;
	while (pos < size && !done) {
		size_t n = size - pos < chunk ? size - pos : chunk;
		mbuf block = mbuf_get_with_size(&pool, n);
		memcpy(block.start, data + pos, n);
		mbuf buf(block, 0, n);
		// feed() may consume less than the buffer (it stops at each data event), so loop.
		while (!buf.empty() && !done) {
			HttpChunkedEvent ev = parser.feed(buf, outputDataEvents);
			if (ev.consumed > buf.size()) {
				__builtin_trap();
			}
			if (ev.type == HttpChunkedEvent::DATA) {
				bodyBytes += ev.data.size();
			}
			if (ev.end || ev.type == HttpChunkedEvent::ERROR || ev.type == HttpChunkedEvent::END) {
				done = true;
			}
			if (ev.consumed == 0 && !done) {
				break;
			}
			buf = mbuf(buf, ev.consumed);
		}
		pos += n;
	}
	(void) bodyBytes;
	return 0;
}
