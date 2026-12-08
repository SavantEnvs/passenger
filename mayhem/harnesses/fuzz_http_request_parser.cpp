// HTTP request head parser used by ServerKit::HttpServer for every client request
// (ServerKit/HttpHeaderParser.h on top of the vendored llhttp), set up exactly as
// HttpServer::reinitializeRequest() does, then fed the raw bytes in socket-sized chunks the
// way HttpServer::onClientDataReceived() does. Byte 0 picks the chunk size and whether
// secure-header mode ("!~" headers from the web-server module) is enabled.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <oxt/initialize.hpp>
#include <ServerKit/Context.h>
#include <ServerKit/HttpRequest.h>
#include <ServerKit/HttpHeaderParser.h>

using namespace Passenger;
using namespace Passenger::ServerKit;
using namespace Passenger::MemoryKit;

static Schema *schema;
static Context *ctx;

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
	oxt::initialize();
	schema = new Schema();
	Json::Value config;
	config["secure_mode_password"] = "s3cret";
	ctx = new Context(*schema, config);
	ctx->mbuf_pool.mbuf_block_chunk_size = 4096 /* ServerKit::Schema default for mbuf_block_chunk_size, as Context::initialize() uses */;
	mbuf_pool_init(&ctx->mbuf_pool);
	return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
	if (size < 1) {
		return -1;
	}
	size_t chunk = (data[0] & 0x7f) + 1;
	bool secure = (data[0] & 0x80) != 0;
	data++;
	size--;

	BaseHttpRequest *req = new BaseHttpRequest();
	HttpHeaderParserState parserState;
	req->httpMajor = 1;
	req->httpMinor = 0;
	req->httpState = BaseHttpRequest::PARSING_HEADERS;
	req->bodyType = BaseHttpRequest::RBT_NO_BODY;
	req->method = HTTP_GET;
	req->wantKeepAlive = false;
	req->responseBegun = false;
	req->detectingNextRequestEarlyReadError = false;
	req->parserState.headerParser = &parserState;
	req->pool = psg_create_pool(PSG_DEFAULT_POOL_SIZE);
	req->queryStringIndex = -1;
	req->bodyError = 0;
	req->nextRequestEarlyReadError = 0;

	HttpHeaderParser<BaseHttpRequest> parser(ctx, &parserState, req, req->pool);
	parser.initialize();
	parserState.secureMode = secure;
	parserState.currentHeader = NULL;

	size_t pos = 0;
	while (pos < size && req->httpState == BaseHttpRequest::PARSING_HEADERS) {
		size_t n = size - pos < chunk ? size - pos : chunk;
		mbuf block = mbuf_get_with_size(&ctx->mbuf_pool, n);
		memcpy(block.start, data + pos, n);
		mbuf buf(block, 0, n);
		size_t ret = parser.feed(buf);
		if (ret > n) {
			__builtin_trap();
		}
		pos += n;
	}

	if (req->httpState != BaseHttpRequest::PARSING_HEADERS
	 && req->httpState != BaseHttpRequest::ERROR)
	{
		// Walk the parsed headers like the Controller does.
		HeaderTable::Iterator it(req->headers);
		while (*it != NULL) {
			(void) psg_lstr_null_terminate(&it->header->key, req->pool);
			(void) psg_lstr_null_terminate(&it->header->val, req->pool);
			it.next();
		}
		(void) req->headers.lookup(P_STATIC_STRING("host"));
		(void) psg_lstr_null_terminate(&req->path, req->pool);
	}

	// A header still being parsed when the input ended or errored holds mbuf references
	// that HttpServer would drop together with the client; drop them here.
	if (parserState.currentHeader != NULL) {
		psg_lstr_deinit(&parserState.currentHeader->key);
		psg_lstr_deinit(&parserState.currentHeader->origKey);
		psg_lstr_deinit(&parserState.currentHeader->val);
	}
	HeaderTable *tables[2] = { &req->headers, &req->secureHeaders };
	for (int t = 0; t < 2; t++) {
		HeaderTable::Iterator it(*tables[t]);
		while (*it != NULL) {
			psg_lstr_deinit(&it->header->key);
			psg_lstr_deinit(&it->header->origKey);
			psg_lstr_deinit(&it->header->val);
			it.next();
		}
		tables[t]->clear();
	}
	psg_lstr_deinit(&req->path);
	psg_destroy_pool(req->pool);
	req->pool = NULL;
	delete req;
	return 0;
}
