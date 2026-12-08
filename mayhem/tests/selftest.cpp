// Known-answer tests for the parsers the fuzz targets exercise. Expected values are taken from
// upstream's own TUT suites (test/cxx/DateParsingTest.cpp, StrIntTools/TemplateTest.cpp,
// ServerKit/CookieUtilsTest.cpp) plus fixed HTTP/url/message vectors. Prints one
// "PASS <name>" / "FAIL <name>" line per check; mayhem/test.sh counts them.
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <oxt/initialize.hpp>
#include <StrIntTools/DateParsing.h>
#include <StrIntTools/Template.h>
#include <StrIntTools/StrIntUtils.h>
#include <ServerKit/CookieUtils.h>
#include <ServerKit/url_parser.h>
#include <ServerKit/Context.h>
#include <ServerKit/HttpRequest.h>
#include <ServerKit/HttpHeaderParser.h>
#include <IOTools/MessageSerialization.h>
#include <jsoncpp/json.h>

using namespace Passenger;
using namespace Passenger::ServerKit;
using namespace std;

static int failures = 0;
static void check(const char *name, bool ok) {
	printf("%s %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) failures++;
}

static bool date(const char *s, long expected, int expectedZone) {
	struct tm tm;
	int zone = 0;
	memset(&tm, 0, sizeof(tm));
	if (!parseImfFixdate(s, s + strlen(s), tm, zone)) return false;
	return zone == expectedZone && (long) parsedDateToTimestamp(tm, zone) == expected;
}

static string tmpl(const char *content, const char *k1 = NULL, const char *v1 = NULL,
	const char *k2 = NULL, const char *v2 = NULL)
{
	StringMap<StaticString> m;
	if (k1) m.set(k1, v1);
	if (k2) m.set(k2, v2);
	return Template::apply(content, m);
}

static string cookie(const char *name, const char **parts) {
	psg_pool_t *pool = psg_create_pool(PSG_DEFAULT_POOL_SIZE);
	LString n, h;
	psg_lstr_init(&n);
	psg_lstr_init(&h);
	psg_lstr_append(&n, pool, name);
	for (; *parts; parts++) psg_lstr_append(&h, pool, *parts);
	LString *r = findCookie(pool, &h, &n);
	string out = "<null>";
	if (r) {
		LString *t = psg_lstr_null_terminate(r, pool);
		out = string(t->start->data, t->size);
	}
	psg_destroy_pool(pool);
	return out;
}

static string urlField(const char *u, int connect, int field) {
	struct http_parser_url p;
	http_parser_url_init(&p);
	if (http_parser_parse_url(u, strlen(u), connect, &p) != 0) return "<err>";
	if (!(p.field_set & (1 << field))) return "<unset>";
	return string(u + p.field_data[field].off, p.field_data[field].len);
}

static Context *ctx;

// Returns "<state>|<method>|<path>|<host>" for a raw request head.
static string parseHead(const char *raw) {
	BaseHttpRequest *req = new BaseHttpRequest();
	HttpHeaderParserState st;
	req->httpState = BaseHttpRequest::PARSING_HEADERS;
	req->bodyType = BaseHttpRequest::RBT_NO_BODY;
	req->method = HTTP_GET;
	req->parserState.headerParser = &st;
	req->pool = psg_create_pool(PSG_DEFAULT_POOL_SIZE);
	req->queryStringIndex = -1;
	HttpHeaderParser<BaseHttpRequest> parser(ctx, &st, req, req->pool);
	parser.initialize();
	st.currentHeader = NULL;
	size_t n = strlen(raw);
	MemoryKit::mbuf block = MemoryKit::mbuf_get_with_size(&ctx->mbuf_pool, n);
	memcpy(block.start, raw, n);
	MemoryKit::mbuf buf(block, 0, n);
	parser.feed(buf);
	string out = req->getHttpStateString();
	if (req->httpState != BaseHttpRequest::ERROR && req->httpState != BaseHttpRequest::PARSING_HEADERS) {
		out += string("|") + llhttp_method_name(req->method);
		LString *p = psg_lstr_null_terminate(&req->path, req->pool);
		out += "|" + string(p->start ? p->start->data : "", p->size);
		const LString *host = req->headers.lookup(P_STATIC_STRING("host"));
		if (host) {
			LString *hh = psg_lstr_null_terminate(host, req->pool);
			out += "|" + string(hh->start->data, hh->size);
		}
		out += "|" + toString(req->aux.bodyInfo.contentLength);
	}
	return out;
}

int main() {
	oxt::initialize();
	setenv("TZ", "UTC", 1);
	tzset();

	// DateParsingTest.cpp
	check("date_rfc1123_2015", date("Thu, 08 Jan 2015 16:20:46 GMT", 1420734046, 0));
	check("date_rfc1123_1994", date("Thu, 01 Dec 1994 16:00:00 GMT", 786297600, 0));
	check("date_nov_1994", date("Sun, 06 Nov 1994 08:49:37 GMT", 784111777, 0));
	check("date_garbage_rejected", !date("not a date", 0, 0));

	// TemplateTest.cpp
	check("tmpl_subst", tmpl("hello {{name}}", "name", "world") == "hello world");
	check("tmpl_multi", tmpl("hello {{name}} and {{name2}}", "name", "joe", "name2", "jane") == "hello joe and jane");
	check("tmpl_unspecified", tmpl("hello {{name}} and {{name2}}!", "name", "joe") == "hello joe and !");
	check("tmpl_default", tmpl("hello {{name|default=joe}} and {{name2|default=jane}}") == "hello joe and jane");
	check("tmpl_escape", tmpl("hello {{name}}", "name", "<joe>") == "hello &lt;joe&gt;");
	check("tmpl_raw", tmpl("hello {{name|raw}}", "name", "<joe>") == "hello <joe>");
	check("tmpl_if", tmpl("hello. {{if morning}}good morning. {{/if}}{{if evening}}good evening. {{/if}}",
		"morning", "true") == "hello. good morning. ");

	// CookieUtilsTest.cpp
	{
		const char *p1[] = { "foo=bar", NULL };
		check("cookie_one_part", cookie("foo", p1) == "bar");
		const char *p2[] = { "fo", "o=", "bar", NULL };
		check("cookie_multi_part", cookie("foo", p2) == "bar");
		const char *p3[] = { "a=1; foo=baz; b=2", NULL };
		check("cookie_middle", cookie("foo", p3) == "baz");
		const char *p4[] = { "a=1; b=2", NULL };
		check("cookie_absent", cookie("foo", p4) == "<null>");
	}

	// url_parser
	check("url_path", urlField("http://example.com:8080/a/b?x=1#f", 0, UF_PATH) == "/a/b");
	check("url_host", urlField("http://example.com:8080/a/b?x=1#f", 0, UF_HOST) == "example.com");
	check("url_port", urlField("http://example.com:8080/a/b?x=1#f", 0, UF_PORT) == "8080");
	check("url_query", urlField("/a?x=1", 0, UF_QUERY) == "x=1");
	check("url_connect", urlField("example.com:443", 1, UF_HOST) == "example.com");
	check("url_bad", urlField("http://[::1", 0, UF_HOST) == "<err>");

	// HTTP request head parser (ServerKit::HttpHeaderParser + llhttp)
	{
		ServerKit::Schema schema;
		ctx = new Context(schema);
		ctx->mbuf_pool.mbuf_block_chunk_size = 4096 /* ServerKit::Schema default for mbuf_block_chunk_size, as Context::initialize() uses */;
		MemoryKit::mbuf_pool_init(&ctx->mbuf_pool);
		check("http_get", parseHead("GET /foo?bar=1 HTTP/1.1\r\nHost: example.com\r\n\r\n")
			== "COMPLETE|GET|/foo?bar=1|example.com|0");
		check("http_post_body", parseHead("POST /up HTTP/1.1\r\nHost: h\r\nContent-Length: 5\r\n\r\n")
			== "PARSING_BODY|POST|/up|h|5");
		check("http_bad", parseHead("GET / HTTP/1.1\r\nHo st\r\n\r\n") == "ERROR");
	}

	// MessageSerialization
	{
		ArrayMessage m;
		const char msg[] = "\x00\x08" "foo\0bar\0";
		m.feed(msg, 10);
		check("array_message", m.done() && !m.hasError() && m.value().size() == 2
			&& m.value()[0] == "foo" && m.value()[1] == "bar");
		ScalarMessage s;
		const char smsg[] = "\x00\x00\x00\x03" "abc";
		s.feed(smsg, 7);
		check("scalar_message", s.done() && !s.hasError() && s.value() == "abc");
	}

	// jsoncpp
	{
		Json::Reader r;
		Json::Value v;
		check("json_parse", r.parse("{\"a\": [1, 2, {\"b\": \"c\"}]}", v) && v["a"][2]["b"].asString() == "c"
			&& v["a"].size() == 3);
		check("json_reject", !r.parse("{\"a\": ", v));
	}

	return failures == 0 ? 0 : 1;
}
