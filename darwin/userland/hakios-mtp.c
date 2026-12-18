/* MTP responder for the loader's MTP interface: --daemon serves kern.hakios.mtp,
 * --stdio ROOT serves framed stdin/stdout for host tests. */
#define _DEFAULT_SOURCE
#define _FILE_OFFSET_BITS 64
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
#include "../../include/board/mtp.h"

#include "oslog.h"

#define MEDIA_ROOT "/private/var/mobile/Media"
#define MOBILE_UID 501
#define STORAGE_ID 0x00010001u

#define TYPE_COMMAND  1
#define TYPE_DATA     2
#define TYPE_RESPONSE 3

#define OP_GET_DEVICE_INFO        0x1001
#define OP_OPEN_SESSION           0x1002
#define OP_CLOSE_SESSION          0x1003
#define OP_GET_STORAGE_IDS        0x1004
#define OP_GET_STORAGE_INFO       0x1005
#define OP_GET_NUM_OBJECTS        0x1006
#define OP_GET_OBJECT_HANDLES     0x1007
#define OP_GET_OBJECT_INFO        0x1008
#define OP_GET_OBJECT             0x1009
#define OP_DELETE_OBJECT          0x100B
#define OP_SEND_OBJECT_INFO       0x100C
#define OP_SEND_OBJECT            0x100D
#define OP_GET_DEVICE_PROP_DESC   0x1014
#define OP_GET_DEVICE_PROP_VALUE  0x1015
#define OP_MOVE_OBJECT            0x1019
#define OP_GET_PARTIAL_OBJECT     0x101B
#define OP_GET_OBJECT_PROPS_SUPPORTED 0x9801
#define OP_GET_OBJECT_PROP_DESC   0x9802
#define OP_GET_OBJECT_PROP_VALUE  0x9803
#define OP_SET_OBJECT_PROP_VALUE  0x9804

#define RC_OK                     0x2001
#define RC_GENERAL_ERROR          0x2002
#define RC_SESSION_NOT_OPEN       0x2003
#define RC_OPERATION_NOT_SUPPORTED 0x2005
#define RC_INCOMPLETE_TRANSFER    0x2007
#define RC_INVALID_STORAGE_ID     0x2008
#define RC_INVALID_OBJECT_HANDLE  0x2009
#define RC_DEVICE_PROP_NOT_SUPPORTED 0x200A
#define RC_STORE_FULL             0x200C
#define RC_ACCESS_DENIED          0x200F
#define RC_PARTIAL_DELETION       0x2012
#define RC_NO_VALID_OBJECT_INFO   0x2015
#define RC_INVALID_PARENT_OBJECT  0x201A
#define RC_INVALID_PARAMETER      0x201D
#define RC_SESSION_ALREADY_OPEN   0x201E
#define RC_OBJECT_PROP_NOT_SUPPORTED 0xA80A

#define FORMAT_UNDEFINED   0x3000
#define FORMAT_ASSOCIATION 0x3001
#define FORMAT_TEXT        0x3004
#define FORMAT_MP3         0x3009
#define FORMAT_JPEG        0x3801
#define FORMAT_PNG         0x380B
#define FORMAT_MP4         0xB982

#define PROP_STORAGE_ID    0xDC01
#define PROP_OBJECT_FORMAT 0xDC02
#define PROP_OBJECT_SIZE   0xDC04
#define PROP_FILE_NAME     0xDC07
#define PROP_PARENT        0xDC0B
#define DEVPROP_FRIENDLY_NAME 0xD402

#define BUF_SIZE HK_MTP_XFER

struct object {
	char *path;
	uint32_t parent;
	uint32_t next_hash;
	int live;
};

static const char *root_path = MEDIA_ROOT;
static int stdio_mode;
static struct object *objects;
static uint32_t object_count, object_capacity;
static uint32_t hash_heads[4096];
static int session_open;
static uint32_t transaction;
static uint32_t link_id;
static int link_lost;

static uint8_t in_buf[BUF_SIZE];
static uint32_t in_at, in_len;
static uint8_t out_buf[BUF_SIZE];
static uint32_t out_len;

static uint32_t pending_handle;
static uint64_t pending_size;
static int pending_valid;

static void
put16(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void
put32(uint8_t *p, uint32_t v)
{
	put16(p, v);
	put16(p + 2, v >> 16);
}

static uint32_t
get16(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8;
}

static uint32_t
get32(const uint8_t *p)
{
	return get16(p) | get16(p + 2) << 16;
}

static void save_logs(int force);

static void
idle_wait(unsigned *idle)
{
	save_logs(0);
	usleep(*idle < 50 ? 1000 : *idle < 500 ? 5000 : 20000);
	if (*idle < 1000) (*idle)++;
}

#ifdef __APPLE__
static int
mtp_call(struct hk_mtp_packet *p, const void *data, struct hk_mtp_status *status, void *out, uint32_t out_max)
{
	static uint8_t request[sizeof(struct hk_mtp_packet) + BUF_SIZE];
	static uint8_t reply[sizeof(struct hk_mtp_status) + BUF_SIZE];
	size_t reply_len = sizeof(struct hk_mtp_status) + out_max;
	memcpy(request, p, sizeof(*p));
	if (p->length && data) memcpy(request + sizeof(*p), data, p->length);
	size_t request_len = sizeof(*p) + (p->op == HK_MTP_WRITE ? p->length : 0);
	if (sysctlbyname("kern.hakios.mtp", reply, &reply_len, request, request_len)) return -1;
	if (reply_len < sizeof(*status)) {
		errno = EIO;
		return -1;
	}
	memcpy(status, reply, sizeof(*status));
	if (out && status->length) {
		if (status->length > out_max || reply_len < sizeof(*status) + status->length) {
			errno = EIO;
			return -1;
		}
		memcpy(out, reply + sizeof(*status), status->length);
	}
	return 0;
}
#endif

static int
transport_attach(void)
{
	if (stdio_mode) {
		link_id = 1;
		return 0;
	}
#ifdef __APPLE__
	struct hk_mtp_packet p = { HK_MTP_ATTACH, 0, 0, 0 };
	struct hk_mtp_status status;
	if (mtp_call(&p, NULL, &status, NULL, 0)) return -1;
	link_id = status.served;
	return 0;
#else
	errno = ENOTSUP;
	return -1;
#endif
}

static int
fill_input(void)
{
	if (in_at == in_len) in_at = in_len = 0;
	if (in_at && in_len == BUF_SIZE) {
		memmove(in_buf, in_buf + in_at, in_len - in_at);
		in_len -= in_at;
		in_at = 0;
	}
	uint32_t room = BUF_SIZE - in_len;
	if (!room) return 0;
	if (stdio_mode) {
		ssize_t n = read(0, in_buf + in_len, room);
		if (n <= 0) exit(0);
		in_len += (uint32_t)n;
		return 1;
	}
#ifdef __APPLE__
	struct hk_mtp_packet p = { HK_MTP_READ, link_id, 0, room };
	struct hk_mtp_status status;
	if (mtp_call(&p, NULL, &status, in_buf + in_len, room)) return -1;
	if (!hk_mtp_live(status.link, status.served) || status.link != link_id) {
		link_lost = 1;
		return -1;
	}
	in_len += status.length;
	return status.length != 0;
#else
	return -1;
#endif
}

static int
need_input(uint32_t bytes)
{
	unsigned idle = 0;
	while (in_len - in_at < bytes) {
		int got = fill_input();
		if (got < 0) return -1;
		if (got == 0) idle_wait(&idle);
		else idle = 0;
	}
	return 0;
}

static int
write_slot(const uint8_t *data, uint32_t length, int end)
{
	if (stdio_mode) {
		uint8_t head[8];
		put32(head, length);
		put32(head + 4, end ? HK_MTP_END : 0);
		if (write(1, head, 8) != 8 || (length && write(1, data, length) != (ssize_t)length)) exit(1);
		return 0;
	}
#ifdef __APPLE__
	unsigned idle = 0;
	for (;;) {
		struct hk_mtp_packet p = { HK_MTP_WRITE, link_id, end ? HK_MTP_END : 0, length };
		struct hk_mtp_status status;
		if (!mtp_call(&p, data, &status, NULL, 0)) return 0;
		if (errno != EAGAIN) {
			link_lost = 1;
			return -1;
		}
		idle_wait(&idle);
	}
#else
	(void)data; (void)length; (void)end;
	return -1;
#endif
}

static int
out_bytes(const void *data, uint32_t length)
{
	const uint8_t *p = data;
	while (length) {
		uint32_t take = BUF_SIZE - out_len;
		if (take > length) take = length;
		memcpy(out_buf + out_len, p, take);
		out_len += take;
		p += take;
		length -= take;
		if (out_len == BUF_SIZE) {
			if (write_slot(out_buf, out_len, 0)) return -1;
			out_len = 0;
		}
	}
	return 0;
}

static int
out_end(void)
{
	int error = write_slot(out_buf, out_len, 1);
	out_len = 0;
	return error;
}

struct blob {
	uint8_t *data;
	uint32_t length, capacity;
};

static void
blob_reserve(struct blob *b, uint32_t more)
{
	if (b->length + more <= b->capacity) return;
	uint32_t want = b->capacity ? b->capacity * 2 : 256;
	while (want < b->length + more) want *= 2;
	uint8_t *grown = realloc(b->data, want);
	if (!grown) abort();
	b->data = grown;
	b->capacity = want;
}

static void
blob8(struct blob *b, uint32_t v)
{
	blob_reserve(b, 1);
	b->data[b->length++] = (uint8_t)v;
}

static void
blob16(struct blob *b, uint32_t v)
{
	blob_reserve(b, 2);
	put16(b->data + b->length, v);
	b->length += 2;
}

static void
blob32(struct blob *b, uint32_t v)
{
	blob_reserve(b, 4);
	put32(b->data + b->length, v);
	b->length += 4;
}

static void
blob64(struct blob *b, uint64_t v)
{
	blob32(b, (uint32_t)v);
	blob32(b, (uint32_t)(v >> 32));
}

static void
blob_string(struct blob *b, const char *s)
{
	uint16_t units[255];
	unsigned n = 0;
	const unsigned char *p = (const unsigned char *)s;
	while (*p && n < 254) {
		uint32_t c = *p++;
		if (c >= 0xf0 && (p[0] & 0xc0) == 0x80 && (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80) {
			c = (c & 7) << 18 | (uint32_t)(p[0] & 0x3f) << 12 | (uint32_t)(p[1] & 0x3f) << 6 | (p[2] & 0x3f);
			p += 3;
		} else if (c >= 0xe0 && (p[0] & 0xc0) == 0x80 && (p[1] & 0xc0) == 0x80) {
			c = (c & 15) << 12 | (uint32_t)(p[0] & 0x3f) << 6 | (p[1] & 0x3f);
			p += 2;
		} else if (c >= 0xc0 && (p[0] & 0xc0) == 0x80) {
			c = (c & 31) << 6 | (p[0] & 0x3f);
			p += 1;
		}
		if (c >= 0x10000) {
			if (n + 2 > 254) break;
			c -= 0x10000;
			units[n++] = (uint16_t)(0xd800 | (c >> 10));
			units[n++] = (uint16_t)(0xdc00 | (c & 0x3ff));
		} else {
			units[n++] = (uint16_t)c;
		}
	}
	if (!n) {
		blob8(b, 0);
		return;
	}
	blob8(b, n + 1);
	for (unsigned i = 0; i < n; i++) blob16(b, units[i]);
	blob16(b, 0);
}

static void
blob_array16(struct blob *b, const uint16_t *v, uint32_t n)
{
	blob32(b, n);
	for (uint32_t i = 0; i < n; i++) blob16(b, v[i]);
}

static int
read_string(const uint8_t *data, uint32_t length, uint32_t *at, char *out, size_t out_size)
{
	if (*at >= length) return -1;
	uint32_t n = data[(*at)++];
	size_t o = 0;
	if (n && *at + 2 * n > length) return -1;
	for (uint32_t i = 0; i < n; i++) {
		uint32_t c = get16(data + *at + 2 * i);
		if (c >= 0xd800 && c < 0xdc00 && i + 1 < n) {
			uint32_t low = get16(data + *at + 2 * (i + 1));
			if (low >= 0xdc00 && low < 0xe000) {
				c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
				i++;
			}
		}
		if (!c) break;
		if (o + 4 >= out_size) return -1;
		if (c < 0x80) {
			out[o++] = (char)c;
		} else if (c < 0x800) {
			out[o++] = (char)(0xc0 | c >> 6);
			out[o++] = (char)(0x80 | (c & 0x3f));
		} else if (c < 0x10000) {
			out[o++] = (char)(0xe0 | c >> 12);
			out[o++] = (char)(0x80 | ((c >> 6) & 0x3f));
			out[o++] = (char)(0x80 | (c & 0x3f));
		} else {
			out[o++] = (char)(0xf0 | c >> 18);
			out[o++] = (char)(0x80 | ((c >> 12) & 0x3f));
			out[o++] = (char)(0x80 | ((c >> 6) & 0x3f));
			out[o++] = (char)(0x80 | (c & 0x3f));
		}
	}
	out[o] = 0;
	*at += 2 * n;
	return 0;
}

static uint32_t
path_hash(const char *s)
{
	uint32_t h = 2166136261u;
	while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
	return h % 4096;
}

static uint32_t
object_find(const char *path)
{
	for (uint32_t h = hash_heads[path_hash(path)]; h; h = objects[h - 1].next_hash)
		if (objects[h - 1].live && !strcmp(objects[h - 1].path, path)) return h;
	return 0;
}

static uint32_t
object_add(const char *path, uint32_t parent)
{
	uint32_t found = object_find(path);
	if (found) {
		objects[found - 1].parent = parent;
		return found;
	}
	if (object_count == object_capacity) {
		uint32_t want = object_capacity ? object_capacity * 2 : 1024;
		struct object *grown = realloc(objects, want * sizeof(*grown));
		if (!grown) return 0;
		objects = grown;
		object_capacity = want;
	}
	struct object *o = &objects[object_count];
	o->path = strdup(path);
	if (!o->path) return 0;
	o->parent = parent;
	o->live = 1;
	uint32_t bucket = path_hash(path);
	o->next_hash = hash_heads[bucket];
	object_count++;
	hash_heads[bucket] = object_count;
	return object_count;
}

static struct object *
object_get(uint32_t handle)
{
	if (!handle || handle > object_count || !objects[handle - 1].live) return NULL;
	return &objects[handle - 1];
}

static void
object_forget_tree(const char *path)
{
	size_t n = strlen(path);
	for (uint32_t i = 0; i < object_count; i++) {
		struct object *o = &objects[i];
		if (o->live && !strncmp(o->path, path, n) && (o->path[n] == 0 || o->path[n] == '/')) o->live = 0;
	}
}

static void
object_rename_tree(const char *from, const char *to)
{
	size_t n = strlen(from);
	for (uint32_t i = 0; i < object_count; i++) {
		struct object *o = &objects[i];
		if (!o->live || strncmp(o->path, from, n) || (o->path[n] != 0 && o->path[n] != '/')) continue;
		char moved[4096];
		if ((size_t)snprintf(moved, sizeof(moved), "%s%s", to, o->path + n) >= sizeof(moved)) continue;
		uint32_t parent = o->parent;
		o->live = 0;
		uint32_t handle = i + 1;
		char *path = strdup(moved);
		if (!path) continue;
		free(o->path);
		o->path = path;
		o->live = 1;
		o->parent = parent;
		uint32_t bucket = path_hash(path);
		o->next_hash = hash_heads[bucket];
		hash_heads[bucket] = handle;
	}
}

static const char *
base_name(const char *path)
{
	const char *slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}

static int
valid_name(const char *name)
{
	return name[0] && strcmp(name, ".") && strcmp(name, "..") && !strchr(name, '/') && strlen(name) < 256;
}

static uint32_t
format_of(const char *path, int dir)
{
	if (dir) return FORMAT_ASSOCIATION;
	const char *dot = strrchr(base_name(path), '.');
	if (!dot) return FORMAT_UNDEFINED;
	if (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg")) return FORMAT_JPEG;
	if (!strcasecmp(dot, ".png")) return FORMAT_PNG;
	if (!strcasecmp(dot, ".mp3")) return FORMAT_MP3;
	if (!strcasecmp(dot, ".mp4") || !strcasecmp(dot, ".m4v") || !strcasecmp(dot, ".mov")) return FORMAT_MP4;
	if (!strcasecmp(dot, ".txt")) return FORMAT_TEXT;
	return FORMAT_UNDEFINED;
}

static void
date_string(char *out, size_t size, time_t t)
{
	struct tm tm;
	gmtime_r(&t, &tm);
	strftime(out, size, "%Y%m%dT%H%M%S", &tm);
}

static int
send_response(uint32_t code, const uint32_t *params, unsigned count)
{
	uint8_t c[32];
	uint32_t length = 12 + 4 * count;
	put32(c, length);
	put16(c + 4, TYPE_RESPONSE);
	put16(c + 6, code);
	put32(c + 8, transaction);
	for (unsigned i = 0; i < count; i++) put32(c + 12 + 4 * i, params[i]);
	return out_bytes(c, length) || out_end();
}

static int
data_header(uint32_t code, uint64_t payload)
{
	uint8_t c[12];
	put32(c, payload + 12 > 0xffffffffu ? 0xffffffffu : (uint32_t)(payload + 12));
	put16(c + 4, TYPE_DATA);
	put16(c + 6, code);
	put32(c + 8, transaction);
	return out_bytes(c, 12);
}

static int
send_data(uint32_t code, const struct blob *b)
{
	return data_header(code, b->length) || out_bytes(b->data, b->length) || out_end();
}

static int
send_file(uint32_t code, int fd, uint64_t offset, uint64_t length)
{
	static uint8_t chunk[BUF_SIZE];
	if (data_header(code, length)) return -1;
	while (length) {
		size_t want = length < sizeof(chunk) ? (size_t)length : sizeof(chunk);
		ssize_t n = pread(fd, chunk, want, (off_t)offset);
		if (n <= 0) {
			memset(chunk, 0, want);
			n = (ssize_t)want;
		}
		if (out_bytes(chunk, (uint32_t)n)) return -1;
		offset += (uint64_t)n;
		length -= (uint64_t)n;
	}
	return out_end();
}

static int
receive_data(struct blob *b, uint32_t *code, uint32_t limit)
{
	if (need_input(12)) return -1;
	uint32_t length = get32(in_buf + in_at);
	uint32_t type = get16(in_buf + in_at + 4);
	*code = get16(in_buf + in_at + 6);
	if (type != TYPE_DATA || length < 12 || length - 12 > limit) return -2;
	in_at += 12;
	length -= 12;
	b->length = 0;
	blob_reserve(b, length ? length : 1);
	while (length) {
		if (need_input(1)) return -1;
		uint32_t take = in_len - in_at;
		if (take > length) take = length;
		memcpy(b->data + b->length, in_buf + in_at, take);
		b->length += take;
		in_at += take;
		length -= take;
	}
	return 0;
}

static int
discard_data(uint64_t length)
{
	while (length) {
		if (need_input(1)) return -1;
		uint32_t take = in_len - in_at;
		if (take > length) take = (uint32_t)length;
		in_at += take;
		length -= take;
	}
	return 0;
}

static int
private_log(const char *path)
{
	return !strncmp(path, HK_VAR_LOG_DIR "/", sizeof(HK_VAR_LOG_DIR));
}

static int
child_path(char *out, size_t size, uint32_t parent, const char *name)
{
	const char *dir = root_path;
	if (parent && parent != 0xffffffffu) {
		struct object *p = object_get(parent);
		if (!p || private_log(p->path)) return -1;
		dir = p->path;
	}
	return (size_t)snprintf(out, size, "%s/%s", dir, name) < size ? 0 : -1;
}

static uint32_t
handle_parent_of(uint32_t parent)
{
	return parent == 0xffffffffu ? 0 : parent;
}

static int
op_device_info(void)
{
	static const uint16_t ops[] = {
		OP_GET_DEVICE_INFO, OP_OPEN_SESSION, OP_CLOSE_SESSION, OP_GET_STORAGE_IDS, OP_GET_STORAGE_INFO,
		OP_GET_NUM_OBJECTS, OP_GET_OBJECT_HANDLES, OP_GET_OBJECT_INFO, OP_GET_OBJECT, OP_DELETE_OBJECT,
		OP_SEND_OBJECT_INFO, OP_SEND_OBJECT, OP_GET_DEVICE_PROP_DESC, OP_GET_DEVICE_PROP_VALUE,
		OP_MOVE_OBJECT, OP_GET_PARTIAL_OBJECT, OP_GET_OBJECT_PROPS_SUPPORTED, OP_GET_OBJECT_PROP_DESC,
		OP_GET_OBJECT_PROP_VALUE, OP_SET_OBJECT_PROP_VALUE,
	};
	static const uint16_t props[] = { DEVPROP_FRIENDLY_NAME };
	static const uint16_t formats[] = {
		FORMAT_UNDEFINED, FORMAT_ASSOCIATION, FORMAT_TEXT, FORMAT_MP3, FORMAT_JPEG, FORMAT_PNG, FORMAT_MP4,
	};
	struct blob b = { 0 };
	blob16(&b, 100);
	blob32(&b, 6);
	blob16(&b, 100);
	blob_string(&b, "microsoft.com: 1.0;");
	blob16(&b, 0);
	blob_array16(&b, ops, sizeof(ops) / sizeof(ops[0]));
	blob_array16(&b, NULL, 0);
	blob_array16(&b, props, 1);
	blob_array16(&b, NULL, 0);
	blob_array16(&b, formats, sizeof(formats) / sizeof(formats[0]));
	blob_string(&b, "HakiOS");
	blob_string(&b, "iPad");
	blob_string(&b, "1.0");
	blob_string(&b, "hakios-mtp");
	int error = send_data(OP_GET_DEVICE_INFO, &b);
	free(b.data);
	return error ? -1 : send_response(RC_OK, NULL, 0);
}

static int
op_storage_info(uint32_t storage)
{
	if (storage != STORAGE_ID) return send_response(RC_INVALID_STORAGE_ID, NULL, 0);
	struct statvfs sv;
	uint64_t total = 0, free_bytes = 0;
	if (!statvfs(root_path, &sv)) {
		total = (uint64_t)sv.f_blocks * sv.f_frsize;
		free_bytes = (uint64_t)sv.f_bavail * sv.f_frsize;
	}
	struct blob b = { 0 };
	blob16(&b, 3);
	blob16(&b, 2);
	blob16(&b, 0);
	blob64(&b, total);
	blob64(&b, free_bytes);
	blob32(&b, 0xffffffffu);
	blob_string(&b, "Internal storage");
	blob_string(&b, "");
	int error = send_data(OP_GET_STORAGE_INFO, &b);
	free(b.data);
	return error ? -1 : send_response(RC_OK, NULL, 0);
}

static int
list_children(uint32_t parent, uint32_t format, struct blob *handles, uint32_t *count)
{
	const char *dir = root_path;
	uint32_t parent_handle = 0;
	if (parent && parent != 0xffffffffu) {
		struct object *p = object_get(parent);
		if (!p || private_log(p->path)) return RC_INVALID_OBJECT_HANDLE;
		dir = p->path;
		parent_handle = parent;
	}
	DIR *d = opendir(dir);
	if (!d) return parent_handle ? RC_INVALID_PARENT_OBJECT : RC_OK;
	struct dirent *e;
	char path[4096];
	while ((e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= sizeof(path)) continue;
		struct stat st;
		if (lstat(path, &st) || (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))) continue;
		if (format && format != format_of(path, S_ISDIR(st.st_mode))) continue;
		uint32_t h = object_add(path, parent_handle);
		if (!h) continue;
		blob32(handles, h);
		(*count)++;
	}
	closedir(d);
	size_t root_len = strlen(root_path);
	if (!strncmp(dir, root_path, root_len) && !strcmp(dir + root_len, "/HakiOS Logs")) {
		static const char *const prefixes[] = { "oslog", "console", "boot", "panic" };
		for (unsigned i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
			int keep = i < 2 ? HK_OSLOG_KEEP : HK_LOG_ROTATE_KEEP;
			for (int j = 1; j <= keep; j++) {
				struct stat st;
				snprintf(path, sizeof(path), HK_VAR_LOG_DIR "/%s-%d.log", prefixes[i], j);
				if (lstat(path, &st) || !S_ISREG(st.st_mode) || (format && format != format_of(path, 0))) continue;
				uint32_t h = object_add(path, parent_handle);
				if (!h) continue;
				blob32(handles, h);
				(*count)++;
			}
		}
	}
	return RC_OK;
}

static int
op_object_handles(uint32_t storage, uint32_t format, uint32_t parent, int count_only)
{
	if (storage != STORAGE_ID && storage != 0xffffffffu) return send_response(RC_INVALID_STORAGE_ID, NULL, 0);
	struct blob handles = { 0 };
	uint32_t count = 0;
	int rc = list_children(parent, format, &handles, &count);
	if (rc != RC_OK) {
		free(handles.data);
		return send_response((uint32_t)rc, NULL, 0);
	}
	if (count_only) {
		free(handles.data);
		return send_response(RC_OK, &count, 1);
	}
	struct blob b = { 0 };
	blob32(&b, count);
	blob_reserve(&b, handles.length);
	if (handles.length) memcpy(b.data + b.length, handles.data, handles.length);
	b.length += handles.length;
	free(handles.data);
	int error = send_data(OP_GET_OBJECT_HANDLES, &b);
	free(b.data);
	return error ? -1 : send_response(RC_OK, NULL, 0);
}

static int
op_object_info(uint32_t handle)
{
	struct object *o = object_get(handle);
	struct stat st;
	if (!o || stat(o->path, &st)) return send_response(RC_INVALID_OBJECT_HANDLE, NULL, 0);
	int dir = S_ISDIR(st.st_mode);
	char created[32], modified[32];
	date_string(created, sizeof(created), st.st_ctime);
	date_string(modified, sizeof(modified), st.st_mtime);
	struct blob b = { 0 };
	blob32(&b, STORAGE_ID);
	blob16(&b, format_of(o->path, dir));
	blob16(&b, 0);
	blob32(&b, dir ? 0 : (st.st_size > 0xffffffffLL ? 0xffffffffu : (uint32_t)st.st_size));
	blob16(&b, 0);
	for (int i = 0; i < 6; i++) blob32(&b, 0);
	blob32(&b, o->parent);
	blob16(&b, dir ? 1 : 0);
	blob32(&b, 0);
	blob32(&b, 0);
	blob_string(&b, base_name(o->path));
	blob_string(&b, created);
	blob_string(&b, modified);
	blob_string(&b, "");
	int error = send_data(OP_GET_OBJECT_INFO, &b);
	free(b.data);
	return error ? -1 : send_response(RC_OK, NULL, 0);
}

static int
op_get_object(uint32_t handle, int partial, uint32_t offset, uint32_t max)
{
	struct object *o = object_get(handle);
	struct stat st;
	if (!o) return send_response(RC_INVALID_OBJECT_HANDLE, NULL, 0);
	int fd = open(o->path, O_RDONLY | O_NOFOLLOW);
	if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode)) {
		if (fd >= 0) close(fd);
		return send_response(RC_INVALID_OBJECT_HANDLE, NULL, 0);
	}
	uint64_t start = partial ? offset : 0, length = (uint64_t)st.st_size;
	if (start > length) start = length;
	length -= start;
	if (partial && length > max) length = max;
	int error = send_file(partial ? OP_GET_PARTIAL_OBJECT : OP_GET_OBJECT, fd, start, length);
	close(fd);
	if (error) return -1;
	uint32_t sent = (uint32_t)length;
	return send_response(RC_OK, &sent, partial ? 1 : 0);
}

static int
remove_tree(const char *path)
{
	struct stat st;
	if (lstat(path, &st)) return -1;
	if (!S_ISDIR(st.st_mode)) return unlink(path);
	DIR *d = opendir(path);
	if (!d) return -1;
	struct dirent *e;
	char child[4096];
	int error = 0;
	while ((e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		if ((size_t)snprintf(child, sizeof(child), "%s/%s", path, e->d_name) >= sizeof(child) || remove_tree(child))
			error = -1;
	}
	closedir(d);
	return rmdir(path) || error ? -1 : 0;
}

static int
op_delete(uint32_t handle)
{
	struct object *o = object_get(handle);
	if (!o) return send_response(handle == 0xffffffffu ? RC_ACCESS_DENIED : RC_INVALID_OBJECT_HANDLE, NULL, 0);
	if (private_log(o->path)) return send_response(RC_ACCESS_DENIED, NULL, 0);
	int error = remove_tree(o->path);
	char *path = strdup(o->path);
	if (path) {
		object_forget_tree(path);
		free(path);
	}
	return send_response(error ? RC_PARTIAL_DELETION : RC_OK, NULL, 0);
}

static void
give_to_mobile(const char *path)
{
	if (!stdio_mode && lchown(path, MOBILE_UID, MOBILE_UID)) return;
}

static int
op_send_object_info(uint32_t storage, uint32_t parent)
{
	struct blob b = { 0 };
	uint32_t code;
	pending_valid = 0;
	int got = receive_data(&b, &code, 64 * 1024);
	if (got == -1) {
		free(b.data);
		return -1;
	}
	if (got || b.length < 52) {
		free(b.data);
		return send_response(RC_NO_VALID_OBJECT_INFO, NULL, 0);
	}
	if (storage != STORAGE_ID && storage != 0) {
		free(b.data);
		return send_response(RC_INVALID_STORAGE_ID, NULL, 0);
	}
	uint32_t format = get16(b.data + 4);
	uint64_t size = get32(b.data + 8);
	uint32_t at = 52;
	char name[1024];
	if (read_string(b.data, b.length, &at, name, sizeof(name)) || !valid_name(name)) {
		free(b.data);
		return send_response(RC_INVALID_PARAMETER, NULL, 0);
	}
	free(b.data);
	char path[4096];
	if (child_path(path, sizeof(path), parent, name)) return send_response(RC_INVALID_PARENT_OBJECT, NULL, 0);
	uint32_t parent_handle = handle_parent_of(parent);
	if (format == FORMAT_ASSOCIATION) {
		if (mkdir(path, 0755) && errno != EEXIST) return send_response(RC_ACCESS_DENIED, NULL, 0);
		give_to_mobile(path);
		uint32_t h = object_add(path, parent_handle);
		if (!h) return send_response(RC_GENERAL_ERROR, NULL, 0);
		uint32_t params[3] = { STORAGE_ID, parent_handle, h };
		return send_response(RC_OK, params, 3);
	}
	struct statvfs sv;
	if (!statvfs(root_path, &sv) && size != 0xffffffffu && (uint64_t)sv.f_bavail * sv.f_frsize < size)
		return send_response(RC_STORE_FULL, NULL, 0);
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return send_response(RC_ACCESS_DENIED, NULL, 0);
	close(fd);
	give_to_mobile(path);
	uint32_t h = object_add(path, parent_handle);
	if (!h) return send_response(RC_GENERAL_ERROR, NULL, 0);
	pending_handle = h;
	pending_size = size;
	pending_valid = 1;
	uint32_t params[3] = { STORAGE_ID, parent_handle, h };
	return send_response(RC_OK, params, 3);
}

static int
op_send_object(void)
{
	if (need_input(12)) return -1;
	uint32_t length = get32(in_buf + in_at);
	uint32_t type = get16(in_buf + in_at + 4);
	if (type != TYPE_DATA || length < 12) return send_response(RC_INVALID_PARAMETER, NULL, 0);
	in_at += 12;
	uint64_t remaining = length - 12;
	if (length == 0xffffffffu) remaining = pending_valid ? pending_size : 0;
	struct object *o = pending_valid ? object_get(pending_handle) : NULL;
	if (!o || private_log(o->path)) {
		if (discard_data(remaining)) return -1;
		return send_response(RC_NO_VALID_OBJECT_INFO, NULL, 0);
	}
	pending_valid = 0;
	int fd = open(o->path, O_WRONLY | O_TRUNC);
	int failed = fd < 0;
	while (remaining) {
		if (need_input(1)) {
			if (fd >= 0) close(fd);
			return -1;
		}
		uint32_t take = in_len - in_at;
		if (take > remaining) take = (uint32_t)remaining;
		if (!failed && write(fd, in_buf + in_at, take) != (ssize_t)take) failed = 1;
		in_at += take;
		remaining -= take;
	}
	if (fd >= 0 && close(fd)) failed = 1;
	return send_response(failed ? RC_INCOMPLETE_TRANSFER : RC_OK, NULL, 0);
}

static int
op_move(uint32_t handle, uint32_t storage, uint32_t parent)
{
	struct object *o = object_get(handle);
	if (!o) return send_response(RC_INVALID_OBJECT_HANDLE, NULL, 0);
	if (private_log(o->path)) return send_response(RC_ACCESS_DENIED, NULL, 0);
	if (storage != STORAGE_ID) return send_response(RC_INVALID_STORAGE_ID, NULL, 0);
	char to[4096], from[4096];
	snprintf(from, sizeof(from), "%s", o->path);
	if (child_path(to, sizeof(to), parent, base_name(from))) return send_response(RC_INVALID_PARENT_OBJECT, NULL, 0);
	size_t n = strlen(from);
	if (!strncmp(to, from, n) && to[n] == '/') return send_response(RC_INVALID_PARENT_OBJECT, NULL, 0);
	if (rename(from, to)) return send_response(RC_ACCESS_DENIED, NULL, 0);
	object_rename_tree(from, to);
	o = object_get(handle);
	if (o) o->parent = handle_parent_of(parent);
	return send_response(RC_OK, NULL, 0);
}

static int
op_device_prop(uint32_t code, int desc)
{
	if (code != DEVPROP_FRIENDLY_NAME) return send_response(RC_DEVICE_PROP_NOT_SUPPORTED, NULL, 0);
	struct blob b = { 0 };
	if (desc) {
		blob16(&b, code);
		blob16(&b, 0xffff);
		blob8(&b, 0);
		blob_string(&b, "HakiOS iPad");
	}
	blob_string(&b, "HakiOS iPad");
	if (desc) blob8(&b, 0);
	int error = send_data(desc ? OP_GET_DEVICE_PROP_DESC : OP_GET_DEVICE_PROP_VALUE, &b);
	free(b.data);
	return error ? -1 : send_response(RC_OK, NULL, 0);
}

static uint32_t
prop_type(uint32_t prop)
{
	switch (prop) {
	case PROP_STORAGE_ID: case PROP_PARENT: return 0x0006;
	case PROP_OBJECT_FORMAT: return 0x0004;
	case PROP_OBJECT_SIZE: return 0x0008;
	case PROP_FILE_NAME: return 0xffff;
	}
	return 0;
}

static int
op_props_supported(void)
{
	static const uint16_t props[] = { PROP_STORAGE_ID, PROP_OBJECT_FORMAT, PROP_OBJECT_SIZE, PROP_FILE_NAME, PROP_PARENT };
	struct blob b = { 0 };
	blob_array16(&b, props, sizeof(props) / sizeof(props[0]));
	int error = send_data(OP_GET_OBJECT_PROPS_SUPPORTED, &b);
	free(b.data);
	return error ? -1 : send_response(RC_OK, NULL, 0);
}

static int
op_prop_desc(uint32_t prop)
{
	uint32_t type = prop_type(prop);
	if (!type) return send_response(RC_OBJECT_PROP_NOT_SUPPORTED, NULL, 0);
	struct blob b = { 0 };
	blob16(&b, prop);
	blob16(&b, type);
	blob8(&b, prop == PROP_FILE_NAME ? 1 : 0);
	if (type == 0x0004) blob16(&b, 0);
	else if (type == 0x0006) blob32(&b, 0);
	else if (type == 0x0008) blob64(&b, 0);
	else blob_string(&b, "");
	blob32(&b, 0);
	blob8(&b, 0);
	int error = send_data(OP_GET_OBJECT_PROP_DESC, &b);
	free(b.data);
	return error ? -1 : send_response(RC_OK, NULL, 0);
}

static int
op_prop_value(uint32_t handle, uint32_t prop)
{
	struct object *o = object_get(handle);
	struct stat st;
	if (!o || stat(o->path, &st)) return send_response(RC_INVALID_OBJECT_HANDLE, NULL, 0);
	struct blob b = { 0 };
	switch (prop) {
	case PROP_STORAGE_ID: blob32(&b, STORAGE_ID); break;
	case PROP_PARENT: blob32(&b, o->parent); break;
	case PROP_OBJECT_FORMAT: blob16(&b, format_of(o->path, S_ISDIR(st.st_mode))); break;
	case PROP_OBJECT_SIZE: blob64(&b, S_ISDIR(st.st_mode) ? 0 : (uint64_t)st.st_size); break;
	case PROP_FILE_NAME: blob_string(&b, base_name(o->path)); break;
	default:
		return send_response(RC_OBJECT_PROP_NOT_SUPPORTED, NULL, 0);
	}
	int error = send_data(OP_GET_OBJECT_PROP_VALUE, &b);
	free(b.data);
	return error ? -1 : send_response(RC_OK, NULL, 0);
}

static int
op_set_prop_value(uint32_t handle, uint32_t prop)
{
	struct blob b = { 0 };
	uint32_t code;
	int got = receive_data(&b, &code, 4096);
	if (got == -1) {
		free(b.data);
		return -1;
	}
	struct object *o = object_get(handle);
	if (!o) {
		free(b.data);
		return send_response(RC_INVALID_OBJECT_HANDLE, NULL, 0);
	}
	if (got || private_log(o->path) || prop != PROP_FILE_NAME) {
		free(b.data);
		return send_response(got ? RC_INVALID_PARAMETER : RC_ACCESS_DENIED, NULL, 0);
	}
	char name[1024], to[4096], from[4096];
	uint32_t at = 0;
	int bad = read_string(b.data, b.length, &at, name, sizeof(name)) || !valid_name(name);
	free(b.data);
	if (bad) return send_response(RC_INVALID_PARAMETER, NULL, 0);
	snprintf(from, sizeof(from), "%s", o->path);
	size_t dir_len = (size_t)(base_name(from) - from);
	if (dir_len + strlen(name) >= sizeof(to)) return send_response(RC_INVALID_PARAMETER, NULL, 0);
	memcpy(to, from, dir_len);
	strcpy(to + dir_len, name);
	if (rename(from, to)) return send_response(RC_ACCESS_DENIED, NULL, 0);
	object_rename_tree(from, to);
	return send_response(RC_OK, NULL, 0);
}

static int
dispatch(uint32_t code, const uint32_t *p)
{
	if (code == OP_GET_DEVICE_INFO) return op_device_info();
	if (code == OP_OPEN_SESSION) {
		if (session_open) {
			uint32_t id = 1;
			return send_response(RC_SESSION_ALREADY_OPEN, &id, 1);
		}
		session_open = 1;
		return send_response(RC_OK, NULL, 0);
	}
	if (!session_open) return send_response(RC_SESSION_NOT_OPEN, NULL, 0);
	switch (code) {
	case OP_CLOSE_SESSION:
		session_open = 0;
		return send_response(RC_OK, NULL, 0);
	case OP_GET_STORAGE_IDS: {
		struct blob b = { 0 };
		blob32(&b, 1);
		blob32(&b, STORAGE_ID);
		int error = send_data(code, &b);
		free(b.data);
		return error ? -1 : send_response(RC_OK, NULL, 0);
	}
	case OP_GET_STORAGE_INFO: return op_storage_info(p[0]);
	case OP_GET_NUM_OBJECTS: return op_object_handles(p[0], p[1], p[2], 1);
	case OP_GET_OBJECT_HANDLES: return op_object_handles(p[0], p[1], p[2], 0);
	case OP_GET_OBJECT_INFO: return op_object_info(p[0]);
	case OP_GET_OBJECT: return op_get_object(p[0], 0, 0, 0);
	case OP_GET_PARTIAL_OBJECT: return op_get_object(p[0], 1, p[1], p[2]);
	case OP_DELETE_OBJECT: return op_delete(p[0]);
	case OP_SEND_OBJECT_INFO: return op_send_object_info(p[0], p[1]);
	case OP_SEND_OBJECT: return op_send_object();
	case OP_MOVE_OBJECT: return op_move(p[0], p[1], p[2]);
	case OP_GET_DEVICE_PROP_DESC: return op_device_prop(p[0], 1);
	case OP_GET_DEVICE_PROP_VALUE: return op_device_prop(p[0], 0);
	case OP_GET_OBJECT_PROPS_SUPPORTED: return op_props_supported();
	case OP_GET_OBJECT_PROP_DESC: return op_prop_desc(p[0]);
	case OP_GET_OBJECT_PROP_VALUE: return op_prop_value(p[0], p[1]);
	case OP_SET_OBJECT_PROP_VALUE: return op_set_prop_value(p[0], p[1]);
	}
	return send_response(RC_OPERATION_NOT_SUPPORTED, NULL, 0);
}

static int
serve_one(void)
{
	if (need_input(12)) return -1;
	uint32_t length = get32(in_buf + in_at);
	uint32_t type = get16(in_buf + in_at + 4);
	if (type != TYPE_COMMAND || length < 12 || length > 32) {
		in_at++;
		return 0;
	}
	if (need_input(length)) return -1;
	uint32_t code = get16(in_buf + in_at + 6);
	transaction = get32(in_buf + in_at + 8);
	uint32_t params[5] = { 0 };
	for (uint32_t i = 0; i < (length - 12) / 4; i++) params[i] = get32(in_buf + in_at + 12 + 4 * i);
	in_at += length;
	return dispatch(code, params);
}

static void
reset_session(void)
{
	session_open = 0;
	pending_valid = 0;
	in_at = in_len = out_len = 0;
	link_lost = 0;
}


#define LOG_DIR MEDIA_ROOT "/HakiOS Logs"
#define LOG_EVERY_S 60

#ifdef __APPLE__
static char *
read_sysctl_alloc(const char *name, size_t *len_out)
{
	size_t len = 0;

	*len_out = 0;
	if (sysctlbyname(name, NULL, &len, NULL, 0) || !len) {
		return NULL;
	}
	char *buf = malloc(len);
	if (!buf) {
		return NULL;
	}
	if (sysctlbyname(name, buf, &len, NULL, 0) || !len) {
		free(buf);
		return NULL;
	}
	*len_out = len;
	return buf;
}

static void
save_mtp_log_buf(const char *file, const void *buf, size_t len)
{
	char path[256];

	if (!buf || !len) {
		return;
	}
	if (!mkdir(LOG_DIR, 0755)) {
		give_to_mobile(LOG_DIR);
	}
	snprintf(path, sizeof(path), LOG_DIR "/%s", file);
	if (hk_write_atomic(path, buf, len) == 0) {
		give_to_mobile(path);
	}
}

static int
persist_previous_log(const char *name, const char *file, const char *prefix, const char *marker)
{
	size_t len = 0;
	errno = 0;
	char *buf = read_sysctl_alloc(name, &len);
	if (!buf) {
		return errno == ENOENT;
	}
	int result = hk_rotate_and_save(HK_VAR_LOG_DIR, prefix, marker, buf, len, HK_LOG_ROTATE_KEEP);
	if (result > 0) {
		fprintf(stderr, "hakios-mtp: persisted previous %s log (%zu bytes) to %s/%s-1.log\n",
		    prefix, len, HK_VAR_LOG_DIR, prefix);
	} else if (result < 0) {
		fprintf(stderr, "hakios-mtp: failed to persist %s, will retry\n", name);
	}
	save_mtp_log_buf(file, buf, len);
	free(buf);
	return result >= 0;
}

static void
persist_previous_logs(void)
{
	static int boot_done, panic_done;
	if (!boot_done) {
		boot_done = persist_previous_log("kern.hakios.lastlog", "previous-boot.log", "boot", ".last-boot-hash");
	}
	if (!panic_done) {
		panic_done = persist_previous_log("kern.hakios.lastpanic", "previous-panic.log", "panic", ".last-panic-hash");
	}
}
#endif

#ifdef __APPLE__
#define METAL_ARGS_MAX 4096
#define METAL_ARGS_SHARED LOG_DIR "/metal.args"
#define METAL_ARGS_PRIVATE "/private/var/hakios/metal.args"

static ssize_t
read_small(const char *path, char *buf, size_t cap)
{
	int fd = open(path, O_RDONLY);
	if (fd < 0) return -1;
	ssize_t n = read(fd, buf, cap);
	close(fd);
	return n;
}

static void
sync_metal_args(void)
{
	char shared[METAL_ARGS_MAX + 1], current[METAL_ARGS_MAX + 1], pending[64];
	ssize_t n = read_small(METAL_ARGS_SHARED, shared, sizeof(shared));
	ssize_t m = read_small(METAL_ARGS_PRIVATE, current, sizeof(current));

	if (n < 0 || n > METAL_ARGS_MAX) return;
	if (n == 0) {
		if (m >= 0 && !unlink(METAL_ARGS_PRIVATE))
			fprintf(stderr, "hakios-mtp: metal.args removed\n");
		return;
	}
	if (m == n && !memcmp(shared, current, (size_t)n)) return;
	mkdir("/private/var/hakios", 0755);
	snprintf(pending, sizeof(pending), "%s.pending", METAL_ARGS_PRIVATE);
	int fd = open(pending, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return;
	ssize_t done = write(fd, shared, (size_t)n);
	close(fd);
	if (done != n || rename(pending, METAL_ARGS_PRIVATE)) {
		unlink(pending);
		return;
	}
	fprintf(stderr, "hakios-mtp: metal.args from HakiOS Logs installed (%zd bytes), used from the next start of each "
	    "process\n", n);
}
#endif

static void
save_logs(int force)
{
#ifdef __APPLE__
	static time_t saved;
	time_t now = time(NULL);

	if (stdio_mode || (!force && now - saved < LOG_EVERY_S)) return;
	saved = now;
	persist_previous_logs();
	sync_metal_args();
	{
		size_t len = 0;
		char *buf = read_sysctl_alloc("kern.hakios.log", &len);
		if (buf) {
			save_mtp_log_buf("current-boot.log", buf, len);
			hk_save_current_log(HK_VAR_LOG_DIR, "current-boot.log", buf, len);
			free(buf);
		}
	}
#else
	(void)force;
#endif
}

int
main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "--stdio")) {
		stdio_mode = 1;
		root_path = argv[2];
		for (;;) serve_one();
	}
	if (argc != 2 || strcmp(argv[1], "--daemon")) {
		fprintf(stderr, "usage: hakios-mtp --daemon | --stdio ROOT\n");
		return 2;
	}
	save_logs(1);
	for (;;) {
		if (transport_attach()) {
			if (errno == ENXIO || errno == ENOENT || errno == EPERM) {
				save_logs(0);
				sleep(10);
				continue;
			}
			sleep(1);
			continue;
		}
		if (!(link_id & 1u)) {
			save_logs(0);
			usleep(200000);
			continue;
		}
		reset_session();
		while (!link_lost && serve_one() == 0) {
		}
	}
}
