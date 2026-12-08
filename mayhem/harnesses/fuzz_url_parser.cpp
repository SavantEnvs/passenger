// Request-target URL parser (ServerKit/url_parser.c, http_parser_parse_url), for both
// normal and CONNECT request targets.
#include <cstddef>
#include <cstdint>
#include <ServerKit/url_parser.h>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	struct http_parser_url u;
	for (int is_connect = 0; is_connect <= 1; is_connect++) {
		http_parser_url_init(&u);
		if (http_parser_parse_url((const char *) data, size, is_connect, &u) == 0) {
			for (int f = 0; f < UF_MAX; f++) {
				if (u.field_set & (1 << f)) {
					// Fields must lie inside the input.
					if ((size_t) u.field_data[f].off + u.field_data[f].len > size) {
						__builtin_trap();
					}
				}
			}
		}
	}
	return 0;
}
