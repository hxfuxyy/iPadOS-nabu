/* Android liblp export-file parser. Candidates never modify a published map. */
#include "dsu_sha256.c"
#define DSU_MAX_EXTENTS 4096
#define DSU_MAX_METADATA (256u << 10)   /* Android's gsid makes 256 KiB of metadata room (geometry max 0x40000, seen on nabu) */
#define LP_GEOMETRY_MAGIC 0x616c4467u
#define LP_HEADER_MAGIC 0x414c5030u
struct dsu_extent {
	uint64_t sector, count;
};
struct dsu_map {
	uint64_t bytes;
	unsigned n;
	struct dsu_extent extent[DSU_MAX_EXTENTS];
};
struct dsu_maps {
	struct dsu_map system, data;
	uint8_t identity[32];
};
static struct dsu_maps dsu_maps;
/* Legacy system-image commands use only the system map. */
#define dsu_extent (dsu_maps.system.extent)
#define dsu_extents (dsu_maps.system.n)
#define dsu_bytes (dsu_maps.system.bytes)
static efi_status dsu_read(efi_block_io *, uint64_t, uint64_t, uint8_t *);
static uint32_t dsu_u32(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t dsu_u64(const uint8_t *p) { return dsu_u32(p) | (uint64_t)dsu_u32(p + 4) << 32; }
static int dsu_hash_ok(const uint8_t *p, unsigned n, unsigned off)
{
	uint8_t hash[32];
	dsu_sha256(p, n, hash, off, 32);
	return memcmp(hash, p + off, 32) == 0;
}
static int dsu_canonical_name(const uint8_t *p)
{
	unsigned i = 0;
	while (i < 36 && p[i])
		i++;
	if (!i || i == 36)
		return 0;
	while (i < 36)
		if (p[i++])
			return 0;
	return 1;
}
static int dsu_name(const uint8_t *p, const char *s)
{
	unsigned i = 0;
	while (i < 36 && s[i] && p[i] == (uint8_t)s[i])
		i++;
	return i < 36 && !s[i] && !p[i];
}
/* Scanner context; direct parser callers need not emit diagnostics. */
static int dsu_diagnosing;
static uint64_t dsu_candidate_at;
static int dsu_bad(const char *why, uint64_t relative, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
	if (dsu_diagnosing)
		print("dsu: LP at %x skipped WHY: %s at +%x (absolute %x), values=%x,%x,%x,%x\n",
		      dsu_candidate_at, why, relative, dsu_candidate_at + relative, a, b, c, d);
	return 0;
}
/* Inspect even unauthenticated exports, but never follow an unbounded descriptor.
 * Names are copied and terminated; malformed tables get no speculative reads. */
static void dsu_describe(const uint8_t *p, uint64_t room, uint64_t at)
{
	dsu_candidate_at = at;
	print("dsu: LP at %x room=%x geometry magic=%x size=%d max=%d slots=%d block=%d checksum=%s\n",
	      at, room, (uint64_t)dsu_u32(p), (uint64_t)dsu_u32(p+4), (uint64_t)dsu_u32(p+40),
	      (uint64_t)dsu_u32(p+44), (uint64_t)dsu_u32(p+48),
	      dsu_u32(p+4) == 52 ? (dsu_hash_ok(p,52,8) ? "ok" : "BAD") : "unchecked(size)");
	if (room < 4096 + 128) {
		print("dsu: header checksum=unchecked(truncated) room=%x\n", room);
		return;
	}
	const uint8_t *h = p + 4096;
	uint64_t hs = dsu_u32(h+8), ts = dsu_u32(h+44);
	int bounded = hs >= 128 && hs <= 256 && hs <= room-4096 && ts <= room-4096-hs;
	uint8_t hash[32];
	if (bounded) dsu_sha256(h+hs, ts, hash, 0, 0);
	print("dsu: header +1000 magic=%x version=%d.%d size=%d tables=%d checksum=%s tables_checksum=%s\n",
	      (uint64_t)dsu_u32(h), (uint64_t)(h[4] | h[5]<<8), (uint64_t)(h[6] | h[7]<<8), hs, ts,
	      bounded ? (dsu_hash_ok(h,hs,12) ? "ok" : "BAD") : "unchecked(bounds)",
	      bounded ? (!memcmp(hash,h+48,32) ? "ok" : "BAD") : "unchecked(bounds)");
	for (unsigned i=0;i<4;i++)
		print("dsu: table %d descriptor +%x offset=%x count=%d stride=%d\n", (uint64_t)i,
		      (uint64_t)(4096+80+12*i), (uint64_t)dsu_u32(h+80+12*i),
		      (uint64_t)dsu_u32(h+84+12*i), (uint64_t)dsu_u32(h+88+12*i));
	if (!bounded) return;
	uint64_t po=dsu_u32(h+80), pn=dsu_u32(h+84), ps=dsu_u32(h+88);
	uint64_t eo=dsu_u32(h+92), en=dsu_u32(h+96), es=dsu_u32(h+100);
	if (ps<52 || es<24 || po>ts || pn>(ts-po)/ps || eo>ts || en>(ts-eo)/es) {
		print("dsu: partition names/sizes unavailable: table bounds\n");
		return;
	}
	for (uint64_t i=0;i<pn;i++) {
		const uint8_t *e=h+hs+po+i*ps;
		char name[37];
		memcpy(name,e,36); name[36]=0;
		/* Keep corrupt names from injecting control characters into device logs. */
		for (unsigned k=0;k<36 && name[k];k++)
			if ((uint8_t)name[k]<32 || (uint8_t)name[k]>126) name[k]='?';
		uint64_t f=dsu_u32(e+40), n=dsu_u32(e+44), bytes=0;
		int ok=f<=en && n<=en-f;
		for (uint64_t j=0;ok && j<n;j++) {
			uint64_t count=dsu_u64(h+hs+eo+(f+j)*es);
			if (count>(~0ULL-bytes)/512) ok=0;
			else bytes+=count*512;
		}
		print("dsu: partition +%x name=%s bytes=%d size_status=%s first=%d extents=%d attrs=%x group=%d\n",
		      4096+hs+po+i*ps, name, bytes, ok ? "ok" : "invalid", f,n,
		      (uint64_t)dsu_u32(e+36),(uint64_t)dsu_u32(e+48));
	}
}
/* Strict supported LP v10.0/10.1/10.2, one physical device named userdata.
 * All mapped partitions are checked, including unknown names; zero targets and
 * overlapping extents are deliberately unsupported. Fail closed on new layouts. */
/* Each short-circuited validation term is reported, not just its category. */
#define DSU_REJECT_IF(condition, why, ...) do { \
	if (condition) { \
		if (dsu_diagnosing) print("dsu: failed check: %s\n", #condition); \
		return dsu_bad(why, __VA_ARGS__); \
	} \
} while (0)
static int dsu_parse_into(const uint8_t *p, uint64_t room, uint64_t sectors, struct dsu_maps *out)
{
	const uint8_t *h, *t, *dev;
	uint32_t hs, ts, off[4], num[4], stride[4];
	uint64_t first, devsize;
	static const uint32_t sizes[4] = {52, 24, 48, 64};
	memset(out, 0, sizeof(*out));
	DSU_REJECT_IF(room < 4096 + 128, "truncated geometry/header", 0, room, 4224, 0, 0);
	DSU_REJECT_IF(dsu_u32(p) != LP_GEOMETRY_MAGIC, "geometry magic/size/checksum/max/slots/block", 0, room, dsu_u32(p+40), dsu_u32(p+44), dsu_u32(p+48));
	DSU_REJECT_IF(dsu_u32(p + 4) != 52, "geometry magic/size/checksum/max/slots/block", 0, room, dsu_u32(p+40), dsu_u32(p+44), dsu_u32(p+48));
	DSU_REJECT_IF(!dsu_hash_ok(p, 52, 8), "geometry magic/size/checksum/max/slots/block", 0, room, dsu_u32(p+40), dsu_u32(p+44), dsu_u32(p+48));
	DSU_REJECT_IF(!dsu_u32(p + 40), "geometry magic/size/checksum/max/slots/block", 0, room, dsu_u32(p+40), dsu_u32(p+44), dsu_u32(p+48));
	DSU_REJECT_IF(dsu_u32(p + 40) > DSU_MAX_METADATA, "geometry magic/size/checksum/max/slots/block", 0, room, dsu_u32(p+40), dsu_u32(p+44), dsu_u32(p+48));
	DSU_REJECT_IF(dsu_u32(p + 40) % 4096, "geometry magic/size/checksum/max/slots/block", 0, room, dsu_u32(p+40), dsu_u32(p+44), dsu_u32(p+48));
	DSU_REJECT_IF(!dsu_u32(p + 44), "geometry magic/size/checksum/max/slots/block", 0, room, dsu_u32(p+40), dsu_u32(p+44), dsu_u32(p+48));
	DSU_REJECT_IF(dsu_u32(p + 44) > 3, "geometry magic/size/checksum/max/slots/block", 0, room, dsu_u32(p+40), dsu_u32(p+44), dsu_u32(p+48));
	DSU_REJECT_IF(dsu_u32(p + 48) != 4096, "geometry magic/size/checksum/max/slots/block", 0, room, dsu_u32(p+40), dsu_u32(p+44), dsu_u32(p+48));
	h = p + 4096;
	hs = dsu_u32(h + 8);
	ts = dsu_u32(h + 44);
	DSU_REJECT_IF(dsu_u32(h) != LP_HEADER_MAGIC, "header magic/version/size/bounds/checksum", 4096, hs, ts, room, dsu_u32(p+40));
	DSU_REJECT_IF(h[4] != 10, "header magic/version/size/bounds/checksum", 4096, hs, ts, room, dsu_u32(p+40));
	DSU_REJECT_IF(h[5], "header magic/version/size/bounds/checksum", 4096, hs, ts, room, dsu_u32(p+40));
	DSU_REJECT_IF(h[6] > 2, "header magic/version/size/bounds/checksum", 4096, hs, ts, room, dsu_u32(p+40));
	DSU_REJECT_IF(h[7], "header magic/version/size/bounds/checksum", 4096, hs, ts, room, dsu_u32(p+40));
	DSU_REJECT_IF(hs != (h[6] >= 2 ? 256u : 128u), "header magic/version/size/bounds/checksum", 4096, hs, ts, room, dsu_u32(p+40));
	DSU_REJECT_IF(hs > room - 4096, "header magic/version/size/bounds/checksum", 4096, hs, ts, room, dsu_u32(p+40));
	DSU_REJECT_IF(ts > room - 4096 - hs, "header magic/version/size/bounds/checksum", 4096, hs, ts, room, dsu_u32(p+40));
	DSU_REJECT_IF(hs + (uint64_t)ts > dsu_u32(p + 40), "header magic/version/size/bounds/checksum", 4096, hs, ts, room, dsu_u32(p+40));
	DSU_REJECT_IF(!dsu_hash_ok(h, hs, 12), "header magic/version/size/bounds/checksum", 4096, hs, ts, room, dsu_u32(p+40));
	if (hs == 256) { /* no virtual A/B flags or unknown header extensions */
		for (unsigned i = 128; i < 256; i++)
			DSU_REJECT_IF(h[i], "unsupported header extension", 4096+i, i, h[i], 0, 0);
	}
	t = h + hs;
	{
		uint8_t hash[32];
		dsu_sha256(t, ts, hash, 0, 0);
		DSU_REJECT_IF(memcmp(hash, h + 48, 32), "tables checksum", 4096+48, hs, ts, 0, 0);
	}
	for (unsigned i = 0; i < 4; i++) {
		off[i] = dsu_u32(h + 80 + 12 * i);
		num[i] = dsu_u32(h + 84 + 12 * i);
		stride[i] = dsu_u32(h + 88 + 12 * i);
		DSU_REJECT_IF(stride[i] != sizes[i], "descriptor stride/bounds", 4096+80+12*i, i, off[i], num[i], stride[i]);
		DSU_REJECT_IF(off[i] > ts, "descriptor stride/bounds", 4096+80+12*i, i, off[i], num[i], stride[i]);
		DSU_REJECT_IF((uint64_t)num[i] * stride[i] > ts - off[i], "descriptor stride/bounds", 4096+80+12*i, i, off[i], num[i], stride[i]);
		for (unsigned j = 0; j < i; j++)
			DSU_REJECT_IF(num[i] && num[j] && off[i] < off[j] + (uint64_t)num[j] * stride[j] && off[j] < off[i] + (uint64_t)num[i] * stride[i], "overlapping tables", 4096+80+12*i, i, j, off[i], off[j]);
	}
	DSU_REJECT_IF(!num[0], "table counts", 4096+80, num[0], num[1], num[2], num[3]);
	DSU_REJECT_IF(num[0] > DSU_MAX_EXTENTS, "table counts", 4096+80, num[0], num[1], num[2], num[3]);
	DSU_REJECT_IF(!num[1], "table counts", 4096+80, num[0], num[1], num[2], num[3]);
	DSU_REJECT_IF(num[1] > DSU_MAX_EXTENTS, "table counts", 4096+80, num[0], num[1], num[2], num[3]);
	DSU_REJECT_IF(num[3] != 1, "table counts", 4096+80, num[0], num[1], num[2], num[3]);
	DSU_REJECT_IF(!num[2], "table counts", 4096+80, num[0], num[1], num[2], num[3]);
	dev = t + off[3];
	first = dsu_u64(dev);
	devsize = dsu_u64(dev + 16);
	DSU_REJECT_IF(!dsu_canonical_name(dev + 24), "userdata device name/flags/alignment/size/bounds", 4096+hs+off[3], first, devsize, sectors, dsu_u32(dev+60));
	DSU_REJECT_IF(!dsu_name(dev + 24, "userdata"), "userdata device name/flags/alignment/size/bounds", 4096+hs+off[3], first, devsize, sectors, dsu_u32(dev+60));
	DSU_REJECT_IF(dsu_u32(dev + 60), "userdata device name/flags/alignment/size/bounds", 4096+hs+off[3], first, devsize, sectors, dsu_u32(dev+60));
	DSU_REJECT_IF(first % 8, "userdata device name/flags/alignment/size/bounds", 4096+hs+off[3], first, devsize, sectors, dsu_u32(dev+60));
	DSU_REJECT_IF(devsize % 4096, "userdata device name/flags/alignment/size/bounds", 4096+hs+off[3], first, devsize, sectors, dsu_u32(dev+60));
	DSU_REJECT_IF(sectors > ~0ULL / 512, "userdata device name/flags/alignment/size/bounds", 4096+hs+off[3], first, devsize, sectors, dsu_u32(dev+60));
	DSU_REJECT_IF(devsize != sectors * 512, "userdata device name/flags/alignment/size/bounds", 4096+hs+off[3], first, devsize, sectors, dsu_u32(dev+60));
	DSU_REJECT_IF(first >= sectors, "userdata device name/flags/alignment/size/bounds", 4096+hs+off[3], first, devsize, sectors, dsu_u32(dev+60));
	DSU_REJECT_IF((dsu_u32(dev + 8) && (dsu_u32(dev + 8) % 4096 || dsu_u32(dev + 12) >= dsu_u32(dev + 8))), "userdata device name/flags/alignment/size/bounds", 4096+hs+off[3], first, devsize, sectors, dsu_u32(dev+60));
	for (unsigned i = 0; i < num[2]; i++) {
		const uint8_t *g = t + off[2] + i * 48;
		DSU_REJECT_IF(!dsu_canonical_name(g), "group name/flags", 4096+hs+off[2]+i*48, i, dsu_u32(g+36), 0, 0);
		DSU_REJECT_IF(dsu_u32(g + 36), "group name/flags", 4096+hs+off[2]+i*48, i, dsu_u32(g+36), 0, 0);
	}
	/* Validate every extent, then prohibit physical overlap even across names. */
	for (unsigned i = 0; i < num[1]; i++) {
		const uint8_t *e = t + off[1] + i * 24;
		uint64_t n = dsu_u64(e), s = dsu_u64(e + 12);
		DSU_REJECT_IF(!n, "extent length/alignment/type/source/bounds", 4096+hs+off[1]+i*24, s, n, dsu_u32(e+8), dsu_u32(e+20));
		DSU_REJECT_IF(n % 8, "extent length/alignment/type/source/bounds", 4096+hs+off[1]+i*24, s, n, dsu_u32(e+8), dsu_u32(e+20));
		DSU_REJECT_IF(s % 8, "extent length/alignment/type/source/bounds", 4096+hs+off[1]+i*24, s, n, dsu_u32(e+8), dsu_u32(e+20));
		DSU_REJECT_IF(dsu_u32(e + 8), "extent length/alignment/type/source/bounds", 4096+hs+off[1]+i*24, s, n, dsu_u32(e+8), dsu_u32(e+20));
		DSU_REJECT_IF(dsu_u32(e + 20), "extent length/alignment/type/source/bounds", 4096+hs+off[1]+i*24, s, n, dsu_u32(e+8), dsu_u32(e+20));
		DSU_REJECT_IF(s < first, "extent length/alignment/type/source/bounds", 4096+hs+off[1]+i*24, s, n, dsu_u32(e+8), dsu_u32(e+20));
		DSU_REJECT_IF(n > sectors, "extent length/alignment/type/source/bounds", 4096+hs+off[1]+i*24, s, n, dsu_u32(e+8), dsu_u32(e+20));
		DSU_REJECT_IF(s > sectors - n, "extent length/alignment/type/source/bounds", 4096+hs+off[1]+i*24, s, n, dsu_u32(e+8), dsu_u32(e+20));
		for (unsigned j = 0; j < i; j++) {
			const uint8_t *q = t + off[1] + j * 24;
			uint64_t qs = dsu_u64(q + 12), qn = dsu_u64(q);
			DSU_REJECT_IF(s < qs + qn && qs < s + n, "physical extent overlap", 4096+hs+off[1]+i*24, i, j, s, qs);
		}
	}
	for (unsigned i = 0; i < num[0]; i++) {
		const uint8_t *e = t + off[0] + i * 52;
		uint32_t f = dsu_u32(e + 40), n = dsu_u32(e + 44);
		uint64_t bytes = 0;
		struct dsu_map *m = dsu_name(e, "system_gsi")	  ? &out->system
				    : dsu_name(e, "userdata_gsi") ? &out->data
								  : NULL;
		DSU_REJECT_IF((m == &out->data && dsu_u32(e + 36)), "partition name/attrs/group/extent range", 4096+hs+off[0]+i*52, dsu_u32(e+36), dsu_u32(e+48), f, n);
		DSU_REJECT_IF(!dsu_canonical_name(e), "partition name/attrs/group/extent range", 4096+hs+off[0]+i*52, dsu_u32(e+36), dsu_u32(e+48), f, n);
		DSU_REJECT_IF(dsu_u32(e + 36) & ~1u, "partition name/attrs/group/extent range", 4096+hs+off[0]+i*52, dsu_u32(e+36), dsu_u32(e+48), f, n);
		DSU_REJECT_IF(dsu_u32(e + 48) >= num[2], "partition name/attrs/group/extent range", 4096+hs+off[0]+i*52, dsu_u32(e+36), dsu_u32(e+48), f, n);
		DSU_REJECT_IF(!n, "partition name/attrs/group/extent range", 4096+hs+off[0]+i*52, dsu_u32(e+36), dsu_u32(e+48), f, n);
		DSU_REJECT_IF(f > num[1], "partition name/attrs/group/extent range", 4096+hs+off[0]+i*52, dsu_u32(e+36), dsu_u32(e+48), f, n);
		DSU_REJECT_IF(n > num[1] - f, "partition name/attrs/group/extent range", 4096+hs+off[0]+i*52, dsu_u32(e+36), dsu_u32(e+48), f, n);
		for (unsigned j = 0; j < i; j++) {
			const uint8_t *q = t + off[0] + j * 52;
			uint32_t qf = dsu_u32(q + 40), qn = dsu_u32(q + 44);
			DSU_REJECT_IF(!memcmp(q, e, 36), "duplicate partition/shared extent ownership", 4096+hs+off[0]+i*52, i, j, f, n);
			DSU_REJECT_IF((f < qf + qn && qf < f + n), "duplicate partition/shared extent ownership", 4096+hs+off[0]+i*52, i, j, f, n);
		}
		for (unsigned j = 0; j < n; j++) {
			const uint8_t *x = t + off[1] + (f + j) * 24;
			uint64_t count = dsu_u64(x);
			DSU_REJECT_IF(count > ~0ULL / 512, "partition size overflow", 4096+hs+off[1]+(f+j)*24, count, bytes, 0, 0);
			DSU_REJECT_IF(bytes > ~0ULL - count * 512, "partition size overflow", 4096+hs+off[1]+(f+j)*24, count, bytes, 0, 0);
			bytes += count * 512;
			if (m) {
				m->extent[j].count = count;
				m->extent[j].sector = dsu_u64(x + 12);
			}
		}
		if (m) {
			m->n = n;
			m->bytes = bytes;
		}
	}
	for (unsigned g = 0; g < num[2]; g++) {
		const uint8_t *group = t + off[2] + g * 48;
		uint64_t total = 0, maximum = dsu_u64(group + 40);
		for (unsigned j = 0; j < g; j++)
			DSU_REJECT_IF(!memcmp(group, t + off[2] + j * 48, 36), "duplicate group", 4096+hs+off[2]+g*48, g, j, 0, 0);
		for (unsigned i = 0; i < num[0]; i++) {
			const uint8_t *part = t + off[0] + i * 52;
			if (dsu_u32(part + 48) != g)
				continue;
			for (unsigned j = 0; j < dsu_u32(part + 44); j++) {
				uint64_t n = dsu_u64(t + off[1] + (dsu_u32(part + 40) + j) * 24) * 512;
				DSU_REJECT_IF(total > ~0ULL - n, "group size overflow", 4096+hs+off[2]+g*48, total, n, 0, 0);
				total += n;
			}
		}
		DSU_REJECT_IF(maximum && total > maximum, "group quota", 4096+hs+off[2]+g*48, total, maximum, g, 0);
	}
	DSU_REJECT_IF(!out->system.n, "missing system_gsi", 4096+hs+off[0], num[0], 0, 0, 0);
	/* Bind the entire export (geometry padding, header, tables), not just first extents. */
	dsu_sha256(p, 4096 + hs + ts, out->identity, 0, 0);
	return 1;
}

#undef DSU_REJECT_IF
