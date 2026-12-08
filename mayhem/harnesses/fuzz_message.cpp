// Agent message wire format (IOTools/MessageSerialization.h): the Uint16/Uint32 length
// readers, ArrayMessage (u16 length + NUL-separated strings) and ScalarMessage (u32 length +
// body), fed incrementally in chunks as they would arrive from a socket.
#include <cstddef>
#include <cstdint>
#include <IOTools/MessageSerialization.h>

using namespace Passenger;

template<typename M>
static void feedChunks(M &m, const uint8_t *data, size_t size, size_t chunk) {
	size_t pos = 0;
	while (pos < size && !m.done()) {
		size_t n = size - pos < chunk ? size - pos : chunk;
		size_t consumed = m.feed((const char *) data + pos, n);
		if (consumed > n) {
			__builtin_trap();
		}
		pos += consumed;
		if (consumed == 0) {
			break;
		}
	}
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	if (size < 1) {
		return -1;
	}
	size_t chunk = (data[0] % 16) + 1;
	data++;
	size--;
	{
		ArrayMessage m;
		feedChunks(m, data, size, chunk);
		if (m.done() && !m.hasError()) {
			const vector<StaticString> &v = m.value();
			size_t total = 0;
			for (size_t i = 0; i < v.size(); i++) {
				total += v[i].size();
			}
			(void) total;
		}
	}
	{
		ScalarMessage m(4096);
		feedChunks(m, data, size, chunk);
		if (m.done() && !m.hasError()) {
			(void) m.value().size();
		}
	}
	{
		Uint32Message m;
		feedChunks(m, data, size, chunk);
		if (m.done()) {
			(void) m.value();
		}
	}
	return 0;
}
