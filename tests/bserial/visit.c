#include "common.h"
#include "record.h"
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static btest_suite_t visit = {
	.name = "bserial/visit",
	.init_per_test = common_fixture_init,
	.cleanup_per_test = common_fixture_cleanup,
};

typedef struct {
	char text[1024];
	size_t len;
	uint32_t depth;
	int num_items;
	int stop_at;
	bool bad_depth;
	bool bad_position;
} dump_t;

static void
dump_printf(dump_t* dump, const char* fmt, ...) {
	va_list args;
	va_start(args, fmt);
	int len = vsnprintf(dump->text + dump->len, sizeof(dump->text) - dump->len, fmt, args);
	va_end(args);
	dump->len += (size_t)len;
}

static bserial_status_t
dump_visit(const bserial_visit_t* item, void* userdata) {
	dump_t* dump = userdata;
	if (++dump->num_items == dump->stop_at) { return BSERIAL_IO_ERROR; }

	bool closes = item->type == BSERIAL_VISIT_ARRAY_END
		|| item->type == BSERIAL_VISIT_TABLE_END
		|| item->type == BSERIAL_VISIT_RECORD_END;
	bool continues = closes
		|| item->type == BSERIAL_VISIT_BLOB_DATA
		|| item->type == BSERIAL_VISIT_BLOB_END;
	if (closes) { --dump->depth; }
	if (item->depth != dump->depth) { dump->bad_depth = true; }
	if (continues && (item->index != 0 || item->key != NULL || item->key_len != 0)) {
		dump->bad_position = true;
	}

	if (item->index > 0) { dump_printf(dump, ","); }
	if (item->key != NULL) { dump_printf(dump, "%.*s=", (int)item->key_len, item->key); }

	switch (item->type) {
		case BSERIAL_VISIT_UINT:
			dump_printf(dump, "u%" PRIu64, item->num.u64);
			break;
		case BSERIAL_VISIT_SINT:
			dump_printf(dump, "s%" PRId64, item->num.s64);
			break;
		case BSERIAL_VISIT_F32:
			dump_printf(dump, "f%g", (double)item->num.f32);
			break;
		case BSERIAL_VISIT_F64:
			dump_printf(dump, "d%g", item->num.f64);
			break;
		case BSERIAL_VISIT_SYMBOL:
			dump_printf(dump, ":%.*s", (int)item->len, item->data);
			break;
		case BSERIAL_VISIT_BLOB_BEGIN:
			dump_printf(dump, "b%" PRIu64 "'", item->len);
			break;
		case BSERIAL_VISIT_BLOB_DATA:
			dump_printf(dump, "%.*s", (int)item->len, item->data);
			break;
		case BSERIAL_VISIT_BLOB_END:
			dump_printf(dump, "'");
			break;
		case BSERIAL_VISIT_ARRAY_BEGIN:
			dump_printf(dump, "%" PRIu64 "[", item->len);
			++dump->depth;
			break;
		case BSERIAL_VISIT_ARRAY_END:
			dump_printf(dump, "]");
			break;
		case BSERIAL_VISIT_TABLE_BEGIN:
			dump_printf(dump, "%" PRIu64 "T[", item->len);
			++dump->depth;
			break;
		case BSERIAL_VISIT_TABLE_END:
			dump_printf(dump, "]");
			break;
		case BSERIAL_VISIT_RECORD_BEGIN:
			dump_printf(dump, "%" PRIu64 "{", item->len);
			++dump->depth;
			break;
		case BSERIAL_VISIT_RECORD_END:
			dump_printf(dump, "}");
			break;
	}

	return BSERIAL_OK;
}

static bool
dump_is(const dump_t* dump, const char* expected) {
	if (strcmp(dump->text, expected) != 0) {
		printf("got      %s\nexpected %s\n", dump->text, expected);
		return false;
	}

	return !dump->bad_depth && !dump->bad_position && dump->depth == 0;
}

static const original_t sample = {
	.num = 42,
	.str = "hello",
	.array_len = 3,
	.array = { 1, -2, 3 },
	.vec2f = { 1.5f, 2.5f },
	.table_len = 2,
	.table = { { 3.f, 4.f }, { 5.f, 6.f } },
};

#define SAMPLE_TABLE_DUMP "2T[2{x=f3,y=f4},2{x=f5,y=f6}]"
#define SAMPLE_DUMP \
	"5{num=s42,str=b5'hello',array=3[s1,s-2,s3],vec2f=2{x=f1.5,y=f2.5},table=" SAMPLE_TABLE_DUMP "}"

static bserial_ctx_t*
make_in_ctx_with_depth(uint32_t max_depth) {
	bserial_ctx_config_t config = common_fixture.ctx_config;
	config.max_depth = max_depth;
	bserial_in_t* in = bserial_mem_init_in(
		&common_fixture.mem_in, common_fixture.mem_out.mem, common_fixture.mem_out.len
	);
	void* mem = barena_malloc(&common_fixture.arena, bserial_ctx_mem_size(config));
	return bserial_make_ctx(mem, config, in, NULL);
}

BTEST(visit, scalars) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	uint64_t u64 = UINT64_MAX;
	int64_t s64 = INT64_MIN;
	float f32 = 1.5f;
	double f64 = -2.25;
	const char* symbol = "foo";
	uint64_t symbol_len = 3;
	BTEST_ASSERT(bserial_uint(ctx, &u64) == BSERIAL_OK);
	BTEST_ASSERT(bserial_sint(ctx, &s64) == BSERIAL_OK);
	BTEST_ASSERT(bserial_f32(ctx, &f32) == BSERIAL_OK);
	BTEST_ASSERT(bserial_f64(ctx, &f64) == BSERIAL_OK);
	BTEST_ASSERT(bserial_symbol(ctx, &symbol, &symbol_len) == BSERIAL_OK);
	BTEST_ASSERT(bserial_symbol(ctx, &symbol, &symbol_len) == BSERIAL_OK);

	ctx = common_fixture_make_in_ctx();
	dump_t dump = { 0 };
	for (int i = 0; i < 6; ++i) {
		BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_OK);
	}
	BTEST_ASSERT(dump_is(&dump, "u18446744073709551615s-9223372036854775808f1.5d-2.25:foo:foo"));
	BTEST_ASSERT(dump.num_items == 6);

	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_IO_ERROR);
	BTEST_ASSERT(bserial_status(ctx) == BSERIAL_IO_ERROR);
}

BTEST(visit, nested) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	original_t rec = sample;
	BTEST_ASSERT(serialize_original(ctx, &rec) == BSERIAL_OK);

	ctx = common_fixture_make_in_ctx();
	dump_t dump = { 0 };
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_OK);
	BTEST_ASSERT(dump_is(&dump, SAMPLE_DUMP));
}

BTEST(visit, empty_containers) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	int len = 0;
	BTEST_ASSERT(bserial_array(ctx, &len) == BSERIAL_OK);
	BTEST_ASSERT(bserial_table(ctx, &len) == BSERIAL_OK);
	BSERIAL_RECORD(ctx) {}
	BTEST_ASSERT(bserial_status(ctx) == BSERIAL_OK);
	uint64_t blob_len = 0;
	BTEST_ASSERT(bserial_blob_u64(ctx, NULL, &blob_len) == BSERIAL_OK);

	ctx = make_in_ctx_with_depth(0);
	dump_t dump = { 0 };
	for (int i = 0; i < 4; ++i) {
		BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_OK);
	}
	BTEST_ASSERT(dump_is(&dump, "0[]0T[]0{}b0''"));
}

BTEST(visit, array_element) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	int len = 3;
	uint64_t first = 1, last = 3, after = 4;
	vec2f_t vec = { 1.f, 2.f };
	BTEST_ASSERT(bserial_array(ctx, &len) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &first) == BSERIAL_OK);
	BTEST_ASSERT(serialize_vec2f(ctx, &vec) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &last) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &after) == BSERIAL_OK);

	ctx = common_fixture_make_in_ctx();
	dump_t dump = { 0 };
	int len2 = 0;
	uint64_t first2 = 0, last2 = 0, after2 = 0;
	BTEST_ASSERT(bserial_array(ctx, &len2) == BSERIAL_OK);
	BTEST_ASSERT(len2 == 3);
	BTEST_ASSERT(bserial_uint(ctx, &first2) == BSERIAL_OK);
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &last2) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &after2) == BSERIAL_OK);
	BTEST_ASSERT(first2 == 1 && last2 == 3 && after2 == 4);
	BTEST_ASSERT(dump_is(&dump, "2{x=f1,y=f2}"));
}

static bserial_status_t
read_original_visiting_table(bserial_ctx_t* ctx, original_t* rec, dump_t* dump) {
	BSERIAL_RECORD(ctx) {
		BSERIAL_KEY(ctx, num) {
			BSERIAL_CHECK_STATUS(bserial_any_int(ctx, &rec->num));
		}

		BSERIAL_KEY(ctx, table) {
			BSERIAL_CHECK_STATUS(bserial_visit(ctx, dump_visit, dump));
		}

		BSERIAL_KEY(ctx, vec2f) {
			BSERIAL_CHECK_STATUS(serialize_vec2f(ctx, &rec->vec2f));
		}
	}

	return bserial_status(ctx);
}

BTEST(visit, record_value) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	original_t rec = sample;
	uint64_t after = 7;
	BTEST_ASSERT(serialize_original(ctx, &rec) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &after) == BSERIAL_OK);

	ctx = common_fixture_make_in_ctx();
	dump_t dump = { 0 };
	original_t rec2 = { 0 };
	uint64_t after2 = 0;
	BTEST_ASSERT(read_original_visiting_table(ctx, &rec2, &dump) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &after2) == BSERIAL_OK);
	BTEST_ASSERT(rec2.num == 42);
	BTEST_ASSERT(rec2.vec2f.x == 1.5f && rec2.vec2f.y == 2.5f);
	BTEST_ASSERT(after2 == 7);
	BTEST_ASSERT(dump_is(&dump, SAMPLE_TABLE_DUMP));
}

BTEST(visit, registers_definitions) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	vec2f_t first = { 1.f, 2.f };
	vec2f_t second = { 3.f, 4.f };
	const char* symbol = "foo";
	uint64_t symbol_len = 3;
	BTEST_ASSERT(serialize_vec2f(ctx, &first) == BSERIAL_OK);
	BTEST_ASSERT(serialize_vec2f(ctx, &second) == BSERIAL_OK);
	BTEST_ASSERT(bserial_symbol(ctx, &symbol, &symbol_len) == BSERIAL_OK);
	BTEST_ASSERT(bserial_symbol(ctx, &symbol, &symbol_len) == BSERIAL_OK);

	ctx = common_fixture_make_in_ctx();
	dump_t dump = { 0 };
	vec2f_t second2 = { 0 };
	const char* symbol2 = NULL;
	uint64_t symbol2_len = 0;
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_OK);
	BTEST_ASSERT(serialize_vec2f(ctx, &second2) == BSERIAL_OK);
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_OK);
	BTEST_ASSERT(bserial_symbol(ctx, &symbol2, &symbol2_len) == BSERIAL_OK);
	BTEST_ASSERT(second2.x == 3.f && second2.y == 4.f);
	BTEST_ASSERT(symbol2_len == 3 && memcmp(symbol2, "foo", 3) == 0);
	BTEST_ASSERT(dump_is(&dump, "2{x=f1,y=f2}:foo"));
}

BTEST(visit, no_visitor_skips) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	original_t rec = sample;
	uint64_t after = 9;
	BTEST_ASSERT(serialize_original(ctx, &rec) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &after) == BSERIAL_OK);

	ctx = common_fixture_make_in_ctx();
	uint64_t after2 = 0;
	BTEST_ASSERT(bserial_visit(ctx, NULL, NULL) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &after2) == BSERIAL_OK);
	BTEST_ASSERT(after2 == 9);
}

BTEST(visit, visitor_stops) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	original_t rec = sample;
	BTEST_ASSERT(serialize_original(ctx, &rec) == BSERIAL_OK);

	ctx = common_fixture_make_in_ctx();
	dump_t dump = { .stop_at = 4 };
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_IO_ERROR);
	BTEST_ASSERT(dump.num_items == 4);
	BTEST_ASSERT(strcmp(dump.text, "5{num=s42,str=b5'") == 0);
	BTEST_ASSERT(bserial_status(ctx) == BSERIAL_IO_ERROR);
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_IO_ERROR);
	BTEST_ASSERT(dump.num_items == 4);
}

typedef struct {
	char data[4096];
	uint64_t declared_len;
	uint64_t len;
	uint64_t max_chunk_len;
	int num_chunks;
	int num_begins;
	int num_ends;
} blob_collector_t;

static bserial_status_t
collect_blob(const bserial_visit_t* item, void* userdata) {
	blob_collector_t* collector = userdata;
	switch (item->type) {
		case BSERIAL_VISIT_BLOB_BEGIN:
			++collector->num_begins;
			collector->declared_len = item->len;
			break;
		case BSERIAL_VISIT_BLOB_DATA:
			if (collector->len + item->len > sizeof(collector->data)) { return BSERIAL_MALFORMED; }
			memcpy(collector->data + collector->len, item->data, item->len);
			collector->len += item->len;
			++collector->num_chunks;
			if (item->len > collector->max_chunk_len) { collector->max_chunk_len = item->len; }
			break;
		case BSERIAL_VISIT_BLOB_END:
			++collector->num_ends;
			break;
		default:
			return BSERIAL_MALFORMED;
	}

	return BSERIAL_OK;
}

BTEST(visit, blob_in_chunks) {
	char data[2 * BSERIAL_SKIP_BLKSIZE + 452];
	for (size_t i = 0; i < sizeof(data); ++i) { data[i] = (char)(i % 251); }

	bserial_ctx_t* ctx = common_fixture.out_ctx;
	uint64_t len = sizeof(data);
	BTEST_ASSERT(bserial_blob_u64(ctx, data, &len) == BSERIAL_OK);

	ctx = common_fixture_make_in_ctx();
	blob_collector_t collector = { 0 };
	BTEST_ASSERT(bserial_visit(ctx, collect_blob, &collector) == BSERIAL_OK);
	BTEST_ASSERT(collector.num_begins == 1 && collector.num_ends == 1);
	BTEST_ASSERT(collector.declared_len == sizeof(data));
	BTEST_ASSERT(collector.num_chunks == 3);
	BTEST_ASSERT(collector.max_chunk_len == BSERIAL_SKIP_BLKSIZE);
	BTEST_ASSERT(collector.len == sizeof(data));
	BTEST_ASSERT(memcmp(collector.data, data, sizeof(data)) == 0);
}

BTEST(visit, depth_limit) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	int len = 1;
	uint64_t value = 1;
	BTEST_ASSERT(bserial_array(ctx, &len) == BSERIAL_OK);
	BTEST_ASSERT(bserial_array(ctx, &len) == BSERIAL_OK);
	BTEST_ASSERT(bserial_array(ctx, &len) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &value) == BSERIAL_OK);

	ctx = make_in_ctx_with_depth(3);
	dump_t dump = { 0 };
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_OK);
	BTEST_ASSERT(dump_is(&dump, "1[1[1[u1]]]"));

	ctx = make_in_ctx_with_depth(2);
	dump = (dump_t){ 0 };
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_MALFORMED);
	BTEST_ASSERT(bserial_status(ctx) == BSERIAL_MALFORMED);
}

BTEST(visit, depth_limit_counts_open_scopes) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	int len = 1;
	uint64_t value = 1;
	BTEST_ASSERT(bserial_array(ctx, &len) == BSERIAL_OK);
	BTEST_ASSERT(bserial_array(ctx, &len) == BSERIAL_OK);
	BTEST_ASSERT(bserial_array(ctx, &len) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &value) == BSERIAL_OK);

	ctx = make_in_ctx_with_depth(3);
	dump_t dump = { 0 };
	int len2 = 0;
	BTEST_ASSERT(bserial_array(ctx, &len2) == BSERIAL_OK);
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_OK);
	BTEST_ASSERT(dump_is(&dump, "1[1[u1]]"));

	ctx = make_in_ctx_with_depth(2);
	dump = (dump_t){ 0 };
	BTEST_ASSERT(bserial_array(ctx, &len2) == BSERIAL_OK);
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_MALFORMED);
}

BTEST(visit, refused_in_write_mode) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	dump_t dump = { 0 };
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_MALFORMED);
	BTEST_ASSERT(dump.num_items == 0);
	BTEST_ASSERT(common_fixture.mem_out.len == 0);
}

BTEST(visit, refused_for_a_table_row) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	vec2f_t rows[] = { { 1.f, 2.f }, { 3.f, 4.f } };
	int len = 2;
	BTEST_ASSERT(bserial_table(ctx, &len) == BSERIAL_OK);
	BTEST_ASSERT(serialize_vec2f(ctx, &rows[0]) == BSERIAL_OK);
	BTEST_ASSERT(serialize_vec2f(ctx, &rows[1]) == BSERIAL_OK);

	ctx = common_fixture_make_in_ctx();
	dump_t dump = { 0 };
	int len2 = 0;
	BTEST_ASSERT(bserial_table(ctx, &len2) == BSERIAL_OK);
	BTEST_ASSERT(bserial_visit(ctx, dump_visit, &dump) == BSERIAL_MALFORMED);
	BTEST_ASSERT(dump.num_items == 0);
}

typedef struct {
	char small[10];
	char large[2 * BSERIAL_SKIP_BLKSIZE + 452];
	float number;
	int kept;
} blobs_t;

static bserial_status_t
serialize_blobs(bserial_ctx_t* ctx, blobs_t* rec, bool only_kept) {
	BSERIAL_RECORD(ctx) {
		if (!only_kept) {
			BSERIAL_KEY(ctx, small) {
				uint64_t len = sizeof(rec->small);
				BSERIAL_CHECK_STATUS(bserial_blob_u64(ctx, rec->small, &len));
			}

			BSERIAL_KEY(ctx, large) {
				uint64_t len = sizeof(rec->large);
				BSERIAL_CHECK_STATUS(bserial_blob_u64(ctx, rec->large, &len));
			}

			BSERIAL_KEY(ctx, number) {
				BSERIAL_CHECK_STATUS(bserial_f32(ctx, &rec->number));
			}
		}

		BSERIAL_KEY(ctx, kept) {
			BSERIAL_CHECK_STATUS(bserial_any_int(ctx, &rec->kept));
		}
	}

	return bserial_status(ctx);
}

BTEST(visit, skips_blobs_on_a_stream_without_skip) {
	bserial_ctx_t* ctx = common_fixture.out_ctx;
	blobs_t rec = { .number = 1.5f, .kept = 5 };
	uint64_t after = 6;
	BTEST_ASSERT(serialize_blobs(ctx, &rec, false) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &after) == BSERIAL_OK);

	ctx = common_fixture_make_in_ctx();
	common_fixture.mem_in.bserial.skip = NULL;
	blobs_t rec2 = { 0 };
	uint64_t after2 = 0;
	BTEST_ASSERT(serialize_blobs(ctx, &rec2, true) == BSERIAL_OK);
	BTEST_ASSERT(bserial_uint(ctx, &after2) == BSERIAL_OK);
	BTEST_ASSERT(rec2.kept == 5);
	BTEST_ASSERT(after2 == 6);
}
