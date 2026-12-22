/*
 * Where the loader finds the Darwin system image on the phone (arch/arm64/boot/src/dsu_extents.c, dsu_place.c),
 * compiled as it is into a host program. The image is stored the way Android stores a "DSU" system:
 * as a partition, system_gsi, described by Android's lp_metadata in the metadata partition and lying
 * in pieces (extents) inside userdata. The loader reads that description from the phone -- and with
 * "oem dsu patch" writes into the image through it (arch/arm64/boot/src/dsu_write.c). So what it takes from the
 * description has to lie inside userdata whatever the description says, and what it writes inside the
 * image's extents whatever it is asked; this is where both are tried.
 *
 *   loader_dsu_test SCENARIO
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "efi.h"

#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"

static char said[131072];
static void
print(const char *format, ...)
{
	va_list ap;
	va_start(ap, format);
	for (; *format; format++) {
		char tmp[80]; const char *out = tmp;
		if (*format != '%') { tmp[0]=*format; tmp[1]=0; }
		else {
			format++;
			if (*format=='s') out=va_arg(ap,const char *);
			else if (*format=='x') snprintf(tmp,sizeof(tmp),"%llx",(unsigned long long)va_arg(ap,uint64_t));
			else if (*format=='d') snprintf(tmp,sizeof(tmp),"%llu",(unsigned long long)va_arg(ap,uint64_t));
			else { tmp[0]=*format; tmp[1]=0; }
		}
		snprintf(said+strlen(said),sizeof(said)-strlen(said),"%s",out);
	}
	va_end(ap);
}

/* what the parts before these two give them in the loader: a buffer to read into, the partitions by name */
static uint8_t ufs_buffer[1024 * 1024];
static efi_block_io *metadata_partition, *userdata_partition, *super_partition;

static efi_block_io *
partition_named(const char *want)
{
	if (strcmp(want, "metadata") == 0) return metadata_partition;
	if (strcmp(want, "userdata") == 0) return userdata_partition;
	if (strcmp(want, "super") == 0) return super_partition;
	return NULL;
}

#include "src/dsu_extents.c"
#include "src/dsu_place.c"
#include "src/dsu_legacy.c"
#include "src/dsu_active.c"
#ifdef DSU_HEAD_REFERENCE
#include "dsu_head_reference.h"
#endif
static void clean_dcache(uint64_t a, uint64_t b);
static void flush_dcache(uint64_t a, uint64_t b)
{
	(void)a;
	(void)b;
}
int dsu_hfs_force;
#include "src/dsu_write.c"
#include "src/dsu_hfs_format.c"
static int dsu_parse(const uint8_t *p, uint64_t n, uint64_t sectors)
{
	static struct dsu_maps tmp;
	memset(&dsu_maps, 0, sizeof(dsu_maps));
	if (!dsu_parse_into(p, n, sectors, &tmp))
		return 0;
	memcpy(&dsu_maps, &tmp, sizeof(tmp));
	return 1;
}
static void seal(uint8_t *p)
{
	uint8_t *h = p + 4096;
	unsigned hs = dsu_u32(h + 8), ts = dsu_u32(h + 44);
	dsu_sha256(p, 52, p + 8, 8, 32);
	dsu_sha256(h + hs, ts, h + 48, 0, 0);
	dsu_sha256(h, hs, h + 12, 12, 32);
}

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
	fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

#define USERDATA_SECTORS        (200ULL << 21)

/* ---- an lp_metadata, as Android's liblp lays one out ----------------------------------------------- */

struct piece { uint64_t sector, count; uint32_t kind; };

static void
put32(uint8_t *at, uint32_t value)
{
	memcpy(at, &value, 4);
}

static void
put64(uint8_t *at, uint64_t value)
{
	memcpy(at, &value, 8);
}

/*
 * A copy at `p': the geometry's block, then the header (its size, the tables' size, where the partitions'
 * and the extents' tables are in them and how large an entry is), then the tables. Two partitions before
 * system_gsi, with an extent each, and one after it. Returns the copy's length.
 */
static uint32_t
metadata(uint8_t *p, const char *name, const struct piece *pieces, uint32_t count)
{
	uint8_t *h = p + 4096, *t = h + 128, *partitions = t, *extents = t + 4 * 52;
	static const char *const others[] = { "userdata_gsi", "scratch", "system_gsi_a" };

	memset(p, 0, 4096 + 128 + 4 * 52 + (count + 3) * 24 + 112);
	put32(p, LP_GEOMETRY_MAGIC);
	put32(p + 4, 52);
	put32(p + 40, DSU_MAX_METADATA);
	put32(p + 44, 2);
	put32(p + 48, 4096);
	put32(h, LP_HEADER_MAGIC);
	h[4] = 10;
	put32(h + 8, 128);
	put32(h + 44, 4 * 52 + (count + 3) * 24 + 112);
	unsigned go = 4 * 52 + (count + 3) * 24, bo = go + 48;
	put32(h + 104, go);
	put32(h + 108, 1);
	put32(h + 112, 48);
	put32(h + 116, bo);
	put32(h + 120, 1);
	put32(h + 124, 64);
	strcpy((char *)t + go, "default");
	put64(t + bo, 8);
	put64(t + bo + 16, USERDATA_SECTORS * 512);
	strcpy((char *)t + bo + 24, "userdata");
	put32(h + 80, 0);
	put32(h + 84, 4);
	put32(h + 88, 52);
	put32(h + 92, 4 * 52);
	put32(h + 96, count + 3);
	put32(h + 100, 24);
	for (unsigned i = 0; i < 4; i++) {
		uint8_t *e = partitions + i * 52;
		unsigned other = i < 2 ? i : 2;

		if (i == 2) {
			strcpy((char *)e, name);
			put32(e + 40, 2);
			put32(e + 44, count);
		} else {
			strcpy((char *)e, others[other]);
			put32(e + 40, i < 2 ? i : count + 2);
			put32(e + 44, 1);
		}
	}
	for (unsigned i = 0; i < count + 3; i++) {
		uint8_t *x = extents + i * 24;

		if (i >= 2 && i < count + 2) {
			put64(x, pieces[i - 2].count);
			put32(x + 8, pieces[i - 2].kind);
			put64(x + 12, pieces[i - 2].sector);
		} else {
			put64(x, 2048);
			put64(x + 12, 4096 + i * 4096);
		}
	}
	seal(p);
	return 4096 + 128 + 4 * 52 + (count + 3) * 24 + 112;
}

static const struct piece two[] = { { 0x100000, 0x4000, 0 }, { 0x900000, 0x1000, 0 } };
static uint8_t copy[65536];

/* ---- scenarios: the description ------------------------------------------------------------------- */

static void
extents_are_taken(void)
{
	uint32_t length = metadata(copy, "system_gsi", two, 2);

	CHECK(dsu_parse(copy, length, USERDATA_SECTORS) == 1, "a description is taken");
	CHECK(dsu_extents == 2 && dsu_extent[0].sector == 0x100000 && dsu_extent[0].count == 0x4000 && dsu_extent[1].sector == 0x900000 &&
	    dsu_extent[1].count == 0x1000, "system_gsi's two extents, not its neighbours': %u, %#llx", dsu_extents, (unsigned long long)dsu_extent[0].sector);
	CHECK(dsu_bytes == 0x5000ULL * 512, "the image's size is theirs together: %llu", (unsigned long long)dsu_bytes);
	{
		const struct piece last[] = { { USERDATA_SECTORS - 8, 8, 0 } };

		CHECK(dsu_parse(copy, metadata(copy, "system_gsi", last, 1), USERDATA_SECTORS) == 1 && dsu_extents == 1, "up to the last sector");
	}
}

/* only the partition of exactly that name */
static void
another_name(void)
{
	CHECK(dsu_parse(copy, metadata(copy, "system_gsi_b", two, 2), USERDATA_SECTORS) == 0, "system_gsi_b is not system_gsi");
	CHECK(dsu_parse(copy, metadata(copy, "system_gs", two, 2), USERDATA_SECTORS) == 0, "nor is system_gs");
	CHECK(dsu_parse(copy, metadata(copy, "xsystem_gsi", two, 2), USERDATA_SECTORS) == 0, "nor xsystem_gsi");
	CHECK(dsu_extents == 0 && dsu_bytes == 0, "nothing is kept of them");
}

/* an extent that does not lie in userdata, however it is written: nothing of the description is used */
static void
outside_userdata(void)
{
	const struct piece past[] = { { 0x100000, 0x4000, 0 }, { USERDATA_SECTORS - 8, 9, 0 } };
	const struct piece beyond[] = { { USERDATA_SECTORS, 8, 0 } };
	const struct piece wraps[] = { { 0xffffffffffffff00ULL, 0x200, 0 } };
	const struct piece huge[] = { { 0x1000, 0xfffffffffffff800ULL, 0 } };
	const struct piece not_linear[] = { { 0x100000, 0x4000, 1 } };

	CHECK(dsu_parse(copy, metadata(copy, "system_gsi", past, 2), USERDATA_SECTORS) == 0, "one sector past userdata's end");
	CHECK(dsu_parse(copy, metadata(copy, "system_gsi", beyond, 1), USERDATA_SECTORS) == 0, "starting at its end");
	CHECK(dsu_parse(copy, metadata(copy, "system_gsi", wraps, 1), USERDATA_SECTORS) == 0, "a start so large that start + length wraps around");
	CHECK(dsu_parse(copy, metadata(copy, "system_gsi", huge, 1), USERDATA_SECTORS) == 0, "a length so large that it does");
	CHECK(dsu_parse(copy, metadata(copy, "system_gsi", not_linear, 1), USERDATA_SECTORS) == 0, "an extent that is not plain sectors");
	CHECK(dsu_extents == 0 && dsu_bytes == 0, "nothing is kept of them: %u extents, %llu bytes", dsu_extents, (unsigned long long)dsu_bytes);
}

/* a description that is not whole or not of the shape known is none */
static void
not_of_the_shape_known(void)
{
	uint32_t length = metadata(copy, "system_gsi", two, 2);
	uint8_t *h = copy + 4096;

	CHECK(dsu_parse(copy, length, USERDATA_SECTORS) == 1, "(it is taken as it is)");
	dsu_extents = 0;
	CHECK(dsu_parse(copy, length - 1, USERDATA_SECTORS) == 0, "tables that do not fit into what was read");
	CHECK(dsu_parse(copy, 4096 + 100, USERDATA_SECTORS) == 0, "a header that does not");
#define BROKEN(offset, value, why) do { uint32_t was; memcpy(&was, h + (offset), 4); put32(h + (offset), (value)); \
	CHECK(dsu_parse(copy, length, USERDATA_SECTORS) == 0, why); put32(h + (offset), was); } while (0)
	BROKEN(0, 0x12345678, "another magic");
	BROKEN(8, 64, "a header too short");
	BROKEN(8, 4096, "a header too long");
	BROKEN(44, 0xfffffff0u, "tables larger than anything");
	BROKEN(84, 1000, "more partitions than the tables hold");
	BROKEN(88, 40, "partition entries too short to have their fields");
	BROKEN(96, 3, "fewer extents than system_gsi says it has");
	BROKEN(96, 0x10000000, "more extents than the tables hold");
	BROKEN(100, 16, "extent entries too short to have their fields");
	BROKEN(92, 0xffffff00u, "an extents' table that starts outside the tables");
	BROKEN(80, 0xffffff00u, "a partitions' table that does");
	CHECK(dsu_extents == 0, "nothing is kept of any");
	CHECK(dsu_parse(copy, length, USERDATA_SECTORS) == 1 && dsu_extents == 2, "(and whole again it is taken)");
	put32(h + 128 + 2 * 52 + 44, 0);
	CHECK(dsu_parse(copy, length, USERDATA_SECTORS) == 0, "an image of no extents");
	put32(h + 128 + 2 * 52 + 44, DSU_MAX_EXTENTS + 1);
	put32(h + 96, DSU_MAX_EXTENTS + 100);
	CHECK(dsu_parse(copy, sizeof(copy), USERDATA_SECTORS) == 0, "more extents than are kept");
}

/* ---- a phone's two partitions ----------------------------------------------------------------------- */

static uint8_t metadata_bytes[2 * 1024 * 1024];
static efi_block_media metadata_media = { .media_id = 3, .block_size = 4096, .last_block = sizeof(metadata_bytes) / 4096 - 1 };
static efi_block_media userdata_media = { .media_id = 9, .block_size = 4096, .last_block = USERDATA_SECTORS / 8 - 1 };
static struct { uint64_t lba, size; } reads[64];
static unsigned read_count;
static efi_status read_status;
static FILE *metadata_file;

static efi_status EFIAPI
metadata_read(struct efi_block_io *self, uint32_t media_id, uint64_t lba, uint64_t size, void *buffer)
{
	if (media_id != 3 || size % 4096 || lba > metadata_media.last_block ||
	    size / 4096 > metadata_media.last_block + 1 - lba || EFI_ERROR(read_status)) {
		return EFI_ERROR(read_status) ? read_status : (EFI_ERROR_BIT | 2);
	}
	if (metadata_file) {
		if (fseeko(metadata_file, lba * 4096, SEEK_SET) || fread(buffer, 1, size, metadata_file) != size)
			return EFI_ERROR_BIT | 7;
		return 0;
	}
	memcpy(buffer, metadata_bytes + lba * 4096, size);
	return 0;
}

/* (userdata has no bytes here: a read is written down, and a block's number put where its data would be) */
static efi_status EFIAPI
userdata_read(struct efi_block_io *self, uint32_t media_id, uint64_t lba, uint64_t size, void *buffer)
{
	if (media_id != 9 || size % 4096 || lba + size / 4096 > USERDATA_SECTORS / 8) {
		return EFI_ERROR_BIT | 2;
	}
	if (read_count < 64) {
		reads[read_count].lba = lba;
		reads[read_count].size = size;
	}
	read_count++;
	if (EFI_ERROR(read_status)) {
		return read_status;
	}
	for (uint64_t i = 0; i < size / 4096; i++) {
		put64((uint8_t *)buffer + i * 4096, lba + i);
	}
	return 0;
}

/* ... but what is written into it is kept, so that it reads back: up to STORED blocks, wherever they are */
#define STORED          4608
static struct { uint64_t lba; bool used; } stored[STORED];
static uint8_t stored_bytes[STORED][4096];
static struct { uint64_t lba, size; } writes[64];
static unsigned write_count, flushes, written_outside;
static uint64_t fail_write_lba = UINT64_MAX;
static unsigned writes_until_failure;
static bool forgetful;
static efi_status write_status, flush_status;
static const struct dsu_map *trace_map;
static FILE *hfs_userdata;

static efi_status EFIAPI
userdata_write(struct efi_block_io *self, uint32_t media_id, uint64_t lba, uint64_t size, void *buffer)
{
	if (write_count < 64) {
		writes[write_count].lba = lba;
		writes[write_count].size = size;
	}
	write_count++;
	if (media_id != 9 || size % 4096 || lba + size / 4096 > USERDATA_SECTORS / 8) {
		return EFI_ERROR_BIT | 2;
	}
	if (EFI_ERROR(write_status)) {
		return write_status;
	}
	if (lba == fail_write_lba && --writes_until_failure == 0)
		return EFI_ERROR_BIT | 7;
	for (uint64_t i = 0; i < size / 4096; i++) {
		bool inside = false;
		unsigned slot = 0;

		const struct dsu_map *m = trace_map ? trace_map : &dsu_maps.system;
		for (unsigned x = 0; x < m->n; x++) {
			inside |= (lba + i) * 8 >= m->extent[x].sector &&
				  (lba + i) * 8 + 8 <= m->extent[x].sector + m->extent[x].count;
		}
		written_outside += !inside;
		if (forgetful || hfs_userdata) {
			continue;
		}
		while (slot < STORED && stored[slot].used && stored[slot].lba != lba + i) {
			slot++;
		}
		if (slot == STORED) {
			return EFI_ERROR_BIT | 9;
		}
		stored[slot].used = true;
		stored[slot].lba = lba + i;
		memcpy(stored_bytes[slot], (uint8_t *)buffer + i * 4096, 4096);
	}
	if (hfs_userdata && !forgetful &&
	    pwrite(fileno(hfs_userdata), buffer, size, lba * 4096) != (ssize_t)size)
		return EFI_ERROR_BIT | 7;
	return 0;
}

static efi_status EFIAPI
userdata_read_back(struct efi_block_io *self, uint32_t media_id, uint64_t lba, uint64_t size, void *buffer)
{
	efi_status status = userdata_read(self, media_id, lba, size, buffer);
	if (hfs_userdata && !EFI_ERROR(status))
		return pread(fileno(hfs_userdata), buffer, size, lba * 4096) == (ssize_t)size ?
		    0 : (EFI_ERROR_BIT | 7);

	for (uint64_t i = 0; !EFI_ERROR(status) && i < size / 4096; i++) {
		for (unsigned slot = 0; slot < STORED && stored[slot].used; slot++) {
			if (stored[slot].lba == lba + i) {
				memcpy((uint8_t *)buffer + i * 4096, stored_bytes[slot], 4096);
			}
		}
	}
	return status;
}

static efi_status EFIAPI
userdata_flush(struct efi_block_io *self)
{
	flushes++;
	return flush_status;
}

static efi_block_io metadata_io = { .media = &metadata_media, .read_blocks = metadata_read };
static efi_block_io userdata_io = { .media = &userdata_media, .read_blocks = userdata_read_back, .write_blocks = userdata_write,
	                            .flush_blocks = userdata_flush };

static void
phone(void)
{
	metadata_partition = &metadata_io;
	userdata_partition = &userdata_io;
	super_partition = NULL;
	memset(metadata_bytes, 0, sizeof(metadata_bytes));
	said[0] = 0;
}

/* the description is found wherever in the metadata partition it lies, once */
static void
found_on_the_phone(void)
{
	efi_block_io *data = NULL;

	phone();
	metadata(metadata_bytes + 0x3000, "system_gsi", two, 2);
	CHECK(dsu_find(&data) == 1 && data == &userdata_io, "found: %s", said);
	CHECK(dsu_extents == 2 && dsu_bytes == 0x5000ULL * 512, "with its extents");

	uint64_t step = sizeof(ufs_buffer) - (DSU_MAX_METADATA + 4096);
	for (uint64_t at = step - 8192; at <= step + 8192; at += 4096) {
		phone();
		metadata(metadata_bytes + at, "system_gsi", two, 2);
		CHECK(dsu_find(&data) == 1, "a copy at %#llx: %s", (unsigned long long)at, said);
		CHECK(strstr(said, "dsu: system_gsi") != NULL &&
			  strstr(strstr(said, "dsu: system_gsi") + 1, "dsu: system_gsi") == NULL,
		      "... is seen once: %s", said);
	}
	phone();
	metadata(metadata_bytes + sizeof(metadata_bytes) - 0x2000, "system_gsi", two, 2);
	CHECK(dsu_find(&data) == 1, "a copy in the partition's last blocks: %s", said);
}

/* two copies that agree are one description; two that differ are none; none is none */
static void
copies(void)
{
	static const struct piece other[] = { { 0x200000, 0x4000, 0 }, { 0x900000, 0x1000, 0 } };
	efi_block_io *data = NULL;

	phone();
	metadata(metadata_bytes + 0x3000, "system_gsi", two, 2);
	metadata(metadata_bytes + 0x80000, "system_gsi", two, 2);
	CHECK(dsu_find(&data) == 1, "two copies that agree: %s", said);
	phone();
	metadata(metadata_bytes + 0x3000, "system_gsi", two, 2);
	metadata(metadata_bytes + 0x80000, "system_gsi", other, 2);
	CHECK(dsu_find(&data) == 0 && strstr(said, "conflicting complete LP maps") != NULL, "two that differ: %s",
	      said);
	phone();
	metadata(metadata_bytes + 0x3000, "system_gsi_b", two, 2);
	CHECK(dsu_find(&data) == 0 && strstr(said, "no valid LP map") != NULL, "none: %s", said);
	phone();
	metadata(metadata_bytes + 0x3000, "system_gsi", two, 2);
	read_status = EFI_ERROR_BIT | 7;
	CHECK(dsu_find(&data) == 0 && strstr(said, "") != NULL, "a partition that cannot be read: %s", said);
	read_status = 0;
	metadata_partition = NULL;
	CHECK(dsu_find(&data) == 0 && strstr(said, "") != NULL, "a phone without the partition: %s", said);
}

/* Every strict rejection class that can be left by a wipe/partial install
 * must be harmless to the valid export, on either side of it in scan order. */
static void damaged_candidates(void)
{
	static const char *why[] = {
		"geometry magic/size/checksum/max/slots/block", "header magic/version/size/bounds/checksum",
		"tables checksum", "descriptor stride/bounds", "table counts",
		"userdata device name/flags/alignment/size/bounds", "group name/flags",
		"extent length/alignment/type/source/bounds", "physical extent overlap",
		"partition name/attrs/group/extent range", "duplicate partition/shared extent ownership",
		"duplicate group", "group quota", "missing system_gsi", "unsupported header extension",
		"overlapping tables"
	};
	for (unsigned order=0;order<2;order++) for (unsigned kind=0;kind<sizeof(why)/sizeof(*why);kind++) {
		phone();
		uint64_t good=order ? 0x3000 : 0x80000, bad=order ? 0x80000 : 0x3000;
		metadata(metadata_bytes+good,"system_gsi",two,2);
		uint8_t *p=metadata_bytes+bad, *h=p+4096, *t=h+128;
		metadata(p,"system_gsi",two,2);
		unsigned eo=dsu_u32(h+92), go=dsu_u32(h+104), bo=dsu_u32(h+116);
		switch(kind) {
		case 0: p[8]^=1; break;
		case 1: h[12]^=1; break;
		case 2: t[0]^=1; break;
		case 3: put32(h+88,51); break;
		case 4: put32(h+84,0); break;
		case 5: put64(t+bo+16,4096); break;
		case 6: put32(t+go+36,1); break;
		case 7: put32(t+eo+20,1); break;
		case 8: put64(t+eo+24+12,4096); break;
		case 9: put32(t+36,1); break;
		case 10: memcpy(t+52,t,36); break;
		case 11:
			memmove(t+bo+48,t+bo,64); memcpy(t+go+48,t+go,48);
			put32(h+108,2); put32(h+116,bo+48); put32(h+44,dsu_u32(h+44)+48); break;
		case 12: put64(t+go+40,4096); break;
		case 13: memcpy(t+2*52,"absent_gsi",11); break;
		case 14: memmove(h+256,t,dsu_u32(h+44)); memset(h+128,0,128);
			h[6]=2; put32(h+8,256); h[128]=1; break;
		case 15: put32(h+92,0); break;
		}
		if(kind>=3) seal(p);
		efi_block_io *bio=NULL;
		CHECK(dsu_find(&bio) && bio==&userdata_io && dsu_maps.data.n==1,
		      "valid export survives kind=%u order=%u: %s",kind,order,said);
		CHECK(strstr(said,why[kind]) && strstr(said,"skipped WHY:") && strstr(said,"selected after full scan"),
		      "specific rejection and selection: %s",said);
		CHECK(strstr(said,"LP at 3000") && strstr(said,"LP at 80000") && strstr(said,"checksum=") &&
		      strstr(said,"name=system_gsi bytes=10485760") && strstr(said,"name=userdata_gsi bytes=1048576"),
		      "device diagnostics carry real values: %s",said);
	}
	phone();
	const struct piece tablet[]={{0x100000,4336893952ULL/512,0}};
	metadata(metadata_bytes+0x80000,"system_gsi",tablet,1);
	uint8_t *p=metadata_bytes+0x80000, *h=p+4096, *t=h+128;
	put64(t+dsu_u32(h+92),17179869184ULL/512);
	put64(t+dsu_u32(h+92)+12,0x2000000);
	seal(p);
	put32(metadata_bytes+0x3000,LP_GEOMETRY_MAGIC);
	efi_block_io *tablet_bio=NULL;
	CHECK(dsu_find(&tablet_bio) && dsu_bytes==4336893952ULL && dsu_maps.data.bytes==17179869184ULL,
	      "tablet sizes survive stale metadata: %s",said);
	CHECK(strstr(said,"name=system_gsi bytes=4336893952") && strstr(said,"name=userdata_gsi bytes=17179869184"),
	      "tablet diagnostic sizes: %s",said);
	phone();
	metadata(metadata_bytes+0x3000,"system_gsi",two,2);
	metadata(metadata_bytes+0x80000,"system_gsi",two,2);
	metadata_bytes[0x80000+100]=1;
	CHECK(dsu_find(&tablet_bio) && strstr(said,"export identity differs"),"same maps, different export: %s",said);

	phone(); metadata(metadata_bytes+0x3000,"system_gsi",two,2);
	put32(metadata_bytes+sizeof(metadata_bytes)-4096,LP_GEOMETRY_MAGIC);
	efi_block_io *bio=NULL;
	CHECK(dsu_find(&bio) && strstr(said,"truncated geometry/header"),"truncated tail: %s",said);
	phone(); put32(metadata_bytes+0x3000,LP_GEOMETRY_MAGIC);
	CHECK(!dsu_find(&bio) && !dsu_maps.system.n && !dsu_maps.data.n && strstr(said,"no valid LP map"),
	      "invalid-only clears published maps: %s",said);
}

#ifdef DSU_HEAD_REFERENCE
/* Differential proof against HEAD itself, including inputs strict LP rejects.
 * HEAD deliberately compares only size/count/first sector, and uses the final
 * accepted copy's later extents. Preserve that behavior with dsudata off. */
static void head_compatibility(void)
{
	for (unsigned kind=0;kind<10;kind++) {
		phone();
		metadata(metadata_bytes+0x3000,"system_gsi",two,2);
		uint8_t *p=metadata_bytes+0x80000;
		metadata(p,"system_gsi",two,2);
		switch(kind) {
		case 0: break;
		case 1: memset(p+4096,0xa5,4096); break;
		case 2: memset(p+4096+128,0,128); break;
		case 3: put32(p+4096+44,~0u); break;
		case 4: p[8]^=1; p[4096+12]^=1; break;
		case 5: p[4096+4]=99; break;
		case 6: put64(p+4096+128+4*52+3*24+12,two[1].sector+8); break;
		case 7: memset(p,0,8192); put32(p,LP_GEOMETRY_MAGIC); break;
		case 8: put64(p+4096+128+4*52+2*24+12,two[0].sector+8); break;
		case 9: memset(metadata_bytes,0,sizeof(metadata_bytes)); break;
		}
		efi_block_io *old=NULL,*now=NULL;
		int expected=head_dsu_find_legacy(&old);
		said[0]=0;
		int actual=dsu_find_legacy(&now);
		CHECK(expected==actual,"HEAD acceptance case %u",kind);
		if(kind<8) CHECK(expected,"HEAD must accept corpus case %u",kind);
		if(expected) {
			CHECK(now==old && dsu_bytes==head_dsu_bytes && dsu_extents==head_dsu_extents,
			      "HEAD selection case %u",kind);
			CHECK(!memcmp(dsu_extent,head_dsu_extent,dsu_extents*sizeof(*dsu_extent)),
			      "all HEAD-selected extents case %u",kind);
		}
	}
}
#endif

/* the image is read through its extents: each read lies in one extent, in whole blocks */
static void
read_through_extents(void)
{
	static uint8_t into[16 * 4096];
	uint64_t first;

	phone();
	dsu_extent[0].sector = 80000, dsu_extent[0].count = 24;
	dsu_extent[1].sector = 16000, dsu_extent[1].count = 16;
	dsu_extents = 2;
	dsu_bytes = 40 * 512;
	CHECK(dsu_read(&userdata_io, 0, 5 * 4096, into) == 0, "the whole image");
	CHECK(read_count == 2 && reads[0].lba == 10000 && reads[0].size == 3 * 4096 && reads[1].lba == 2000 && reads[1].size == 2 * 4096,
	    "two reads, one for each extent: %u, %llu + %llu, %llu + %llu", read_count, (unsigned long long)reads[0].lba, (unsigned long long)reads[0].size,
	    (unsigned long long)reads[1].lba, (unsigned long long)reads[1].size);
	memcpy(&first, into + 3 * 4096, 8);
	CHECK(first == 2000, "the second extent's blocks follow the first's in the buffer");
	read_count = 0;
	CHECK(dsu_read(&userdata_io, 2 * 4096, 2 * 4096, into) == 0 && read_count == 2 && reads[0].lba == 10002 && reads[0].size == 4096 &&
	    reads[1].lba == 2000 && reads[1].size == 4096, "a piece across the two");
	read_count = 0;
	CHECK(dsu_read(&userdata_io, 4 * 4096, 4096, into) == 0 && read_count == 1 && reads[0].lba == 2001, "a piece of the second only");
	read_count = 0;
	CHECK(EFI_ERROR(dsu_read(&userdata_io, 4 * 4096, 2 * 4096, into)), "past the image's end");
	CHECK(EFI_ERROR(dsu_read(&userdata_io, 5 * 4096, 4096, into)), "from its end");
	CHECK(dsu_read(&userdata_io, 0xfffffffffffff000ULL, 2 * 4096, into) == (EFI_ERROR_BIT | 2), "an offset so large that offset + length wraps around");
	CHECK(EFI_ERROR(dsu_read(&userdata_io, 512, 4096, into)) && EFI_ERROR(dsu_read(&userdata_io, 0, 512, into)), "not in whole blocks");
	CHECK(read_count == 0, "none of them reads anything");
	read_status = EFI_ERROR_BIT | 7;
	CHECK(dsu_read(&userdata_io, 0, 4096, into) == (EFI_ERROR_BIT | 7), "a read that fails is passed on");
	read_status = 0;
	dsu_extent[0].sector = 80001;
	read_count = 0;
	CHECK(EFI_ERROR(dsu_read(&userdata_io, 0, 4096, into)) && read_count == 0, "an extent off the storage's blocks");
}

/* ---- writing into the image ------------------------------------------------------------------------- */

static uint8_t patch[9u << 20];

/* an image of two extents, 3 and 2 blocks, the second lower on the storage than the first */
static void
image(void)
{
	phone();
	dsu_extent[0].sector = 80000, dsu_extent[0].count = 24;
	dsu_extent[1].sector = 16000, dsu_extent[1].count = 16;
	dsu_extents = 2;
	dsu_bytes = 40 * 512;
	for (unsigned i = 0; i < sizeof(patch); i++) {
		patch[i] = (uint8_t)(i * 31 + (i >> 12));
	}
}

/* what is written goes where the extents say that part of the image lies, is flushed and read back */
static void
written_through_extents(void)
{
	static uint8_t back[5 * 4096];

	image();
	CHECK(dsu_write(&userdata_io, 4096, patch, 4 * 4096) == 1, "the image's last four blocks: %s", said);
	CHECK(write_count == 2 && writes[0].lba == 10001 && writes[0].size == 2 * 4096 && writes[1].lba == 2000 && writes[1].size == 2 * 4096,
	    "two writes, each inside one extent: %u, %llu + %llu, %llu + %llu", write_count, (unsigned long long)writes[0].lba,
	    (unsigned long long)writes[0].size, (unsigned long long)writes[1].lba, (unsigned long long)writes[1].size);
	CHECK(written_outside == 0, "%u blocks were written outside the image's extents", written_outside);
	CHECK(flushes == 2, "each write is flushed before it is read back: %u", flushes);
	CHECK(dsu_read(&userdata_io, 4096, 4 * 4096, back) == 0 && memcmp(back, patch, 4 * 4096) == 0, "the image reads back as written");
	memset(back, 0, sizeof(back));
	CHECK(dsu_read(&userdata_io, 0, 4096, back) == 0 && back[8] == 0 && *(uint64_t *)back == 10000, "what was not written is untouched");
	write_count = 0;
	CHECK(dsu_write(&userdata_io, 4 * 4096, patch + 4096, 4096) == 1 && write_count == 1 && writes[0].lba == 2001 && writes[0].size == 4096,
	    "the image's last block alone: %u writes, at %llu", write_count, (unsigned long long)writes[0].lba);
	CHECK(written_outside == 0, "%u blocks were written outside the image's extents", written_outside);
}

/* asked for more than the image, or for less than whole blocks: nothing is written */
static void
only_inside_the_image(void)
{
	image();
	CHECK(dsu_write(&userdata_io, 4 * 4096, patch, 2 * 4096) == 0, "one block past the image's end");
	CHECK(dsu_write(&userdata_io, 5 * 4096, patch, 4096) == 0, "from its end");
	CHECK(dsu_write(&userdata_io, 0, patch, 6 * 4096) == 0, "more than all of it");
	CHECK(dsu_write(&userdata_io, 512, patch, 4096) == 0 && dsu_write(&userdata_io, 0, patch, 512) == 0, "not in whole blocks");
	said[0] = 0;
	CHECK(dsu_write(&userdata_io, 0xfffffffffffff000ULL, patch, 2 * 4096) == 0 && strstr(said, "not whole blocks inside the image") != NULL,
	    "an offset so large that offset + length wraps around is refused as what it is: %s", said);
	CHECK(write_count == 0 && written_outside == 0, "none of them writes anything: %u writes", write_count);
	CHECK(strstr(said, "not whole blocks inside the image") != NULL, "and why is said: %s", said);
	dsu_extent[0].sector = 80001;
	CHECK(dsu_write(&userdata_io, 0, patch, 4096) == 0 && write_count == 0, "an extent off the storage's blocks");
	userdata_media.block_size = 0;
	CHECK(dsu_write(&userdata_io, 0, patch, 4096) == 0 && write_count == 0, "a storage that gives no block size");
	userdata_media.block_size = 4096;
}

/* a write that fails, or that does not read back as written: said, and nothing more is written */
static void
not_written_is_said(void)
{
	image();
	forgetful = true;
	CHECK(dsu_write(&userdata_io, 0, patch, 5 * 4096) == 0, "a storage that does not keep what it is given");
	CHECK(write_count == 1 && strstr(said, "failed or did not read back") != NULL, "said after the first piece, the second is not tried: %u, %s",
	    write_count, said);
	forgetful = false;
	write_count = 0;
	write_status = EFI_ERROR_BIT | 7;
	CHECK(dsu_write(&userdata_io, 0, patch, 5 * 4096) == 0 && write_count == 1, "a write that fails");
	write_status = 0;
	write_count = 0;
	read_status = EFI_ERROR_BIT | 7;
	CHECK(dsu_write(&userdata_io, 0, patch, 5 * 4096) == 0 && write_count == 1, "a read back that fails");
	read_status = 0;
}

/* a long piece goes in pieces no larger than the buffer it is read back into */
static void
long_patch(void)
{
	phone();
	dsu_extent[0].sector = 800000, dsu_extent[0].count = (17u << 20) / 512;
	dsu_extents = 1;
	dsu_bytes = 17u << 20;
	for (unsigned i = 0; i < sizeof(patch); i++) {
		patch[i] = (uint8_t)(i * 13 + (i >> 11));
	}
	CHECK(dsu_write(&userdata_io, 4u << 20, patch, sizeof(patch)) == 1, "9 MB at 4 MB of the image: %s", said);
	CHECK(write_count == 2 && writes[0].lba == 100000 + 1024 && writes[0].size == 8u << 20 && writes[1].lba == 100000 + 1024 + 2048 &&
	    writes[1].size == 1u << 20, "8 MB, then the rest behind it: %u writes, %llu + %llu", write_count, (unsigned long long)writes[0].lba,
	    (unsigned long long)writes[0].size);
	CHECK(written_outside == 0, "%u blocks were written outside the image's extent", written_outside);
}

/* Execute the real mailbox dispatch too, not just its map helper. */
static struct {
	struct {
		uint64_t write_first;
	} own;
} test_platform;
#define PLAT (&test_platform)
#include "src/block_page.h"
#define BLOCK_BUFFER_SIZE 32768
static struct loader_block block_shared;
static efi_block_io *block_bios[BLOCK_MAX_PARTS];
static int block_dsu_part = 0, block_data_part = 1, block_write_part = -1, block_data_writable;
static uint64_t hc_refused_reads, block_writes_refused, block_writes, block_write_bytes;
static uint8_t block_buffer[BLOCK_BUFFER_SIZE];
static uint8_t service_buffer[BLOCK_BUFFER_SIZE];
static uint8_t *block_dma_buffer = service_buffer;
#define READ_SYSREG(r) 0ULL

static void clean_dcache(uint64_t a, uint64_t b)
{
	(void)a;
	(void)b;
}
static int hc_list_is_uefis(void) { return 1; }
static uint32_t ufs_crc32(const uint8_t *p, uint64_t n)
{
	uint32_t v = 0;
	while (n--)
		v = v * 33 + *p++;
	return v;
}
static int block_data_requested, block_data_auto, block_hfs_requested, block_write_requested;
static char block_data_identity[65];
#define str_eq(a, b) (!strcmp(a, b))
#include "src/ufs_storage.c"
#include "src/ufs_poll.c"
static void ask_data(unsigned part, unsigned op, uint64_t lba, uint64_t count)
{
	block_shared.ask.part = part;
	block_shared.ask.op = op;
	block_shared.ask.lba = lba;
	block_shared.ask.count = count;
	block_shared.ask.request++;
	block_poll();
	CHECK(block_shared.answer.answered == block_shared.ask.request, "mailbox completed");
}
static void mailbox_confinement(void)
{
	image();
	memcpy(&dsu_maps.data, &dsu_maps.system, sizeof(dsu_maps.data));
	trace_map = &dsu_maps.data;
	for (unsigned i = 0; i < 4; i++) {
		block_bios[i] = &userdata_io;
		block_shared.part[i].blocks = i < 2 ? 5 : USERDATA_SECTORS / 8;
		block_shared.part[i].block_size = 4096;
	}
	block_shared.parts = 4;
	memset(block_buffer, 0xa5, sizeof(block_buffer));
	memcpy(block_dma_buffer, patch, 20480);
	block_data_writable = 1;
	ask_data(1, BLOCK_OP_WRITE, 1, 4);
	CHECK(!block_shared.answer.status && write_count == 2 && !written_outside,
	      "real dispatcher crosses data extents");
	unsigned before = write_count;
	ask_data(1, BLOCK_OP_WRITE, 4, 2);
	CHECK(block_shared.answer.status, "data past end");
	ask_data(1, BLOCK_OP_WRITE, ~0ULL, 2);
	CHECK(block_shared.answer.status, "data overflow");
	ask_data(0, BLOCK_OP_WRITE, 0, 1);
	CHECK(block_shared.answer.status, "system write refused");
	ask_data(2, BLOCK_OP_WRITE, 0, 1);
	CHECK(block_shared.answer.status, "physical userdata write refused");
	ask_data(3, BLOCK_OP_WRITE, 0, 1);
	CHECK(block_shared.answer.status, "whole unit write refused");
	block_data_writable = 0;
	block_shared.data_writable = 1;
	ask_data(1, BLOCK_OP_WRITE, 0, 1);
	CHECK(block_shared.answer.status, "shared offer cannot grant private capability");
	CHECK(write_count == before, "no forbidden physical writes");
	ask_data(1, BLOCK_OP_READ, 0, 1);
	CHECK(!block_shared.answer.status, "read without write capability");
	memset(block_dma_buffer, 0x5a, BLOCK_BUFFER_SIZE);
	unsigned reads_before = read_count;
	ask_data(0, BLOCK_OP_READ, 1, 4);
	CHECK(!block_shared.answer.status && read_count == reads_before + 2 &&
	      !memcmp(block_dma_buffer, patch, 4 * 4096) && block_dma_buffer[4 * 4096] == 0x5a,
	      "system page-in reads the two extents into the service buffer");
	CHECK(block_buffer[0] == 0xa5 && block_buffer[sizeof(block_buffer) - 1] == 0xa5,
	      "mailbox never uses the static log readback buffer");
	block_data_writable = 1;
	flush_status = EFI_ERROR_BIT | 7;
	ask_data(1, BLOCK_OP_FLUSH, 0, 0);
	CHECK(block_shared.answer.status, "mailbox flush failure");
	flush_status = 0;
	ask_data(1, BLOCK_OP_FLUSH, 0, 0);
	CHECK(!block_shared.answer.status, "mailbox flush success");
}

static void hostile_dual_maps(void)
{
	uint32_t len = metadata(copy, "system_gsi", two, 2);
	uint8_t *h = copy + 4096, *t = h + 128;
	CHECK(dsu_parse(copy, len, USERDATA_SECTORS) && dsu_maps.data.n == 1, "dual maps");
	char id[65];
	for(unsigned i=0;i<32;i++) snprintf(id+2*i,3,"%02x",dsu_maps.identity[i]);
	CHECK(dsu_identity_matches(id),"exact installer identity matches");
	id[63]=id[63]=='0' ? '1' : '0';
	CHECK(!dsu_identity_matches(id) && !dsu_identity_matches(""),"wrong/missing identity refused");
	uint8_t digest[32];
	dsu_sha256((const uint8_t *)"abc", 3, digest, 0, 0);
	static const uint8_t abc[32] = {0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40,
					0xde, 0x5d, 0xae, 0x22, 0x23, 0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17,
					0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};
	CHECK(!memcmp(digest, abc, 32), "independent SHA-256 vector");
	for (unsigned i = 0; i < len; i++) {
		if (i >= 52 && i < 4096)
			continue;
		copy[i] ^= 1;
		CHECK(!dsu_parse(copy, len, USERDATA_SECTORS), "checksum byte %u", i);
		copy[i] ^= 1;
	}
#define MUTATE(stmt)                                                                                                   \
	do {                                                                                                           \
		metadata(copy, "system_gsi", two, 2);                                                                  \
		stmt;                                                                                                  \
		seal(copy);                                                                                            \
		CHECK(!dsu_parse(copy, len, USERDATA_SECTORS), "hostile semantic: %s", #stmt);                         \
	} while (0)
	unsigned eo = dsu_u32(h + 92), bo = dsu_u32(h + 116);
	MUTATE(put32(t + eo + 20, 1));
	MUTATE(put64(t + eo, 0));
	MUTATE(put64(t + eo + 12, 4097));
	MUTATE(put64(t + eo + 24 + 12, 4096));
	MUTATE(put64(t + eo + 2 * 24 + 12, 4096));
	MUTATE(put64(t + eo + 3 * 24 + 12, two[0].sector));
	MUTATE(memcpy(t + 52, t, 36));
	MUTATE(put64(t + bo + 16, USERDATA_SECTORS * 512 - 4096));
	MUTATE(t[bo + 24] = 'x');
	MUTATE(put64(t + dsu_u32(h + 104) + 40, 4096));
	MUTATE(put32(h + 92, 0));
	MUTATE(put32(t + 40, 2));
	MUTATE(put64(t + eo, ~0ULL));
#undef MUTATE
	metadata(copy, "system_gsi", two, 2);
	memcpy(t, "absent_data", 12);
	seal(copy);
	CHECK(dsu_parse(copy, len, USERDATA_SECTORS) && !dsu_maps.data.n, "missing data keeps system readable");
	phone();
	metadata(metadata_bytes + 0x3000, "system_gsi", two, 2);
	struct piece later[2] = {two[0], two[1]};
	later[1].sector += 8;
	metadata(metadata_bytes + 0x80000, "system_gsi", later, 2);
	efi_block_io *bio = NULL;
	CHECK(!dsu_find(&bio) && !dsu_maps.system.n && !dsu_maps.data.n,
	      "later extent conflict clears capability");
	CHECK(strstr(said,"conflict system_gsi extent=1 sector=900000/900008 count=4096/4096"),
	      "valid conflict gives both extent values: %s",said);
}
static void data_confinement(void)
{
	image();
	memcpy(&dsu_maps.data, &dsu_maps.system, sizeof(dsu_maps.data));
	dsu_maps.system.extent[0].sector = 1000000;
	dsu_maps.system.n = 1;
	dsu_maps.system.bytes = 12288;
	trace_map = &dsu_maps.data;
	CHECK(!dsu_data_request(&userdata_io, 1, 1, 4, patch, sizeof(patch), 1), "fragmented data write");
	CHECK(write_count == 2 && writes[0].lba == 10001 && writes[1].lba == 2000 && !written_outside,
	      "physical write trace confined");
	static uint8_t back[16384];
	CHECK(!dsu_data_request(&userdata_io, 0, 1, 4, back, sizeof(back), 0) && !memcmp(back, patch, sizeof(back)),
	      "data readback");
	unsigned before = write_count;
	CHECK(EFI_ERROR(dsu_data_request(&userdata_io, 1, 0, 1, patch, sizeof(patch), 0)), "gate off");
	CHECK(EFI_ERROR(dsu_data_request(&userdata_io, 1, 4, 2, patch, sizeof(patch), 1)), "past end");
	CHECK(EFI_ERROR(dsu_data_request(&userdata_io, 1, ~0ULL, 2, patch, sizeof(patch), 1)), "overflow");
	CHECK(EFI_ERROR(dsu_data_request(&userdata_io, 1, 0, 2, patch, 4096, 1)), "buffer bound");
	CHECK(write_count == before, "rejected requests issue no writes");
	CHECK(!dsu_data_request(&userdata_io, 2, 0, 0, patch, sizeof(patch), 1), "explicit flush");
	flush_status = EFI_ERROR_BIT | 3;
	CHECK(!dsu_data_request(&userdata_io, 2, 0, 0, patch, sizeof(patch), 1), "uncached unsupported flush");
	CHECK(!dsu_data_request(&userdata_io, 1, 0, 1, patch, sizeof(patch), 1), "uncached verified write");
	userdata_media.write_caching = 1;
	CHECK(EFI_ERROR(dsu_flush(&userdata_io)), "cached unsupported flush");
	userdata_io.flush_blocks = NULL;
	before = write_count;
	CHECK(EFI_ERROR(dsu_data_request(&userdata_io, 1, 0, 1, patch, sizeof(patch), 1)) &&
	    before == write_count, "no cached write without flush");
	userdata_io.flush_blocks = userdata_flush;
	userdata_media.write_caching = 0;
	flush_status = EFI_ERROR_BIT | 7;
	CHECK(EFI_ERROR(dsu_data_request(&userdata_io, 2, 0, 0, patch, sizeof(patch), 1)), "flush failure");
	CHECK(EFI_ERROR(dsu_data_request(&userdata_io, 1, 0, 1, patch, sizeof(patch), 1)), "write flush failure");
	flush_status = 0;
	before = write_count;
	dsu_maps.data.extent[1].sector++;
	CHECK(EFI_ERROR(dsu_data_request(&userdata_io, 1, 0, 5, patch, sizeof(patch), 1)) && write_count == before,
	      "later malformed piece preflight writes NOTHING");
}

static int
hfs_package_test(const char *file)
{
	static uint8_t package[1024 * 1024];
	efi_block_io *bio;
	phone();
	uint8_t *lp = metadata_bytes + 0x3000;
	metadata(lp, "system_gsi", two, 2);
	uint8_t *header = lp + 4096;
	uint8_t *ext = header + 128 + dsu_u32(header + 92);
	put64(ext, 16384);
	put64(ext + 12, 0x200000);
	seal(lp);
	if (!dsu_find(&bio))
		return 1;
	if (!file) {
		for (unsigned i = 0; i < 32; i++)
			printf("%02x", dsu_maps.identity[i]);
		puts("");
		return 0;
	}

	FILE *f = fopen(file, "rb");
	if (!f)
		return 1;
	size_t size = fread(package, 1, sizeof(package), f);
	fclose(f);
	if (size <= 3 * 4096 + 64 || size == sizeof(package))
		return 1;
	trace_map = &dsu_maps.data;
	package[size - 1] ^= 1;
	CHECK(!dsu_hfs_install(package, size) && !write_count, "wrong identity refused");
	package[size - 1] ^= 1;
	CHECK(!dsu_hfs_install(package, size - 1) && !write_count, "short package refused");
	size_t backup = size - 4096 - 64 + 3072;
	package[1027] ^= 1;
	package[backup + 3] ^= 1;
	CHECK(!dsu_hfs_install(package, size) && !write_count, "wrong HFSX version refused");
	package[1027] ^= 1;
	package[backup + 3] ^= 1;
	forgetful = true;
	CHECK(!dsu_hfs_install(package, size) && write_count == 1, "readback failure stops before headers");
	forgetful = false;
	write_count = flushes = 0;
	CHECK(dsu_hfs_install(package, size), "installing the Python package succeeds");
	CHECK(write_count == 3 && !written_outside && flushes == 3, "all writes confined and flushed");
	CHECK(writes[0].lba == 0x40001 && writes[1].lba == 0x407ff && writes[2].lba == 0x40000,
	      "metadata, backup header, primary header, in that order");
	CHECK(!dsu_hfs_install(package, size) && write_count == 3, "existing HFS+ refused");
	return failures ? 1 : 0;
}

/* Build LP metadata for two data extents, with the split inside the catalog. */
static void
hfs_format_lp(uint64_t size)
{
	const struct dsu_hfs_layout layout = dsu_hfs_layout(size / 4096);
	const uint64_t split = (uint64_t)(layout.catalog + 3) * 4096;
	uint8_t *lp = metadata_bytes + 0x3000;
	const struct piece data[] = {
		{0x200000, split / 512, 0}, {0x400000, (size - split) / 512, 0}
	};
	metadata(lp, "userdata_gsi", data, 2);
	uint8_t *table = lp + 4096 + 128;
	memset(table, 0, 36);
	memcpy(table, "system_gsi", sizeof("system_gsi"));
	seal(lp);
}

static int
hfs_format_test(const char *file, uint64_t size, bool ext4, const char *package_path)
{
	uint8_t sector[4096];
	efi_block_io *data = NULL;

	phone();
	hfs_format_lp(size);
	if (!dsu_find(&data))
		return 1;
	if (!file) {
		for (unsigned i = 0; i < 32; i++)
			printf("%02x", dsu_maps.identity[i]);
		puts("");
		return 0;
	}
	hfs_userdata = tmpfile();
	if (!hfs_userdata || ftruncate(fileno(hfs_userdata), (userdata_media.last_block + 1) * 4096))
		return 1;
	trace_map = &dsu_maps.data;
	memset(sector, 0, sizeof(sector));
	if (ext4) {
		memset(sector + 1024, 0x5a, 1024);
		sector[1024 + 56] = 0x53;
		sector[1024 + 57] = 0xef;
	}
	CHECK(dsu_map_write(data, trace_map, 0, sector, sizeof(sector)), "seed primary sector");
	CHECK(dsu_map_write(data, trace_map, size - sizeof(sector), sector, sizeof(sector)), "seed tail");
	const struct dsu_hfs_layout layout = dsu_hfs_layout(size / sizeof(sector));
	const uint32_t last_nodes[] = { layout.catalog - 1, layout.attributes - 1, layout.next - 1 };
	memset(sector, 0xa5, sizeof(sector));
	for (unsigned i = 0; i < sizeof(last_nodes) / sizeof(last_nodes[0]); ++i)
		CHECK(dsu_map_write(data, trace_map, (uint64_t)last_nodes[i] * sizeof(sector),
		    sector, sizeof(sector)), "seed unused B-tree node with old data");
	unsigned before = write_count;
	if (package_path) {
		FILE *input = fopen(package_path, "rb");
		static uint8_t package[2 * 1024 * 1024];
		if (!input)
			return 1;
		size_t bytes = fread(package, 1, sizeof(package), input);
		if (fclose(input) || bytes <= 3 * 4096 + 64 || bytes == sizeof(package))
			return 1;

		package[1024 + 272 + 16] ^= 1;
		package[bytes - 4096 - 64 + 3072 + 272 + 16] ^= 1;
		CHECK(!dsu_hfs_install(package, bytes) && write_count == before, "compact fork geometry validated");
		package[1024 + 272 + 16] ^= 1;
		package[bytes - 4096 - 64 + 3072 + 272 + 16] ^= 1;
		fail_write_lba = trace_map->extent[0].sector / 8;
		writes_until_failure = 1;
		CHECK(!dsu_hfs_install(package, bytes), "compact primary commit failure reported");
		fail_write_lba = UINT64_MAX;
		CHECK(dsu_hfs_install(package, bytes), "compact install retries after alternate header write");
		CHECK(!written_outside, "compact writes confined");
	} else {
		read_status = EFI_ERROR_BIT | 7;
		CHECK(!dsu_hfs_prepare(data) && write_count == before, "read failure is non-destructive");
		read_status = 0;
		fail_write_lba = trace_map->extent[0].sector / 8;
		writes_until_failure = 2;
		CHECK(!dsu_hfs_prepare(data), "primary commit failure reported");
		CHECK(!dsu_map_read(data, trace_map, size - sizeof(sector), sizeof(sector), sector) &&
		      dsu_hfs_signature(sector + DSU_HFS_ALT), "alternate written before primary");
		fail_write_lba = UINT64_MAX;
		CHECK(dsu_find(&data) && dsu_hfs_prepare(data), "retry through a freshly discovered map");
		CHECK(strstr(said, "dsudata: formatted empty HFS+") && !written_outside,
		      "format logged and writes confined");
	}

	FILE *out = fopen(file, "wb");
	if (!out)
		return 1;
	CHECK(!dsu_map_read(data, trace_map, 0, sizeof(sector), sector), "read volume header");
	uint32_t end = dsu_hfs_be32(sector + DSU_HFS_HEADER + 52);
	for (uint32_t i = 0; i < end; i++) {
		CHECK(!dsu_map_read(data, trace_map, (uint64_t)i * sizeof(sector), sizeof(sector), sector),
		      "read formatted block %u", i);
		CHECK(fwrite(sector, 1, sizeof(sector), out) == sizeof(sector), "export metadata");
	}
	CHECK(!fseeko(out, size - sizeof(sector), SEEK_SET), "seek to alternate");
	CHECK(!dsu_map_read(data, trace_map, size - sizeof(sector), sizeof(sector), sector), "read alternate");
	CHECK(fwrite(sector, 1, sizeof(sector), out) == sizeof(sector) && !fclose(out), "export alternate");

	before = write_count;
	CHECK(dsu_hfs_prepare(data) && write_count == before, "clean volume never reformatted");
	CHECK(!dsu_map_read(data, trace_map, 0, sizeof(sector), sector), "read primary");
	sector[DSU_HFS_HEADER + 6] &= ~1u;
	CHECK(dsu_map_write(data, trace_map, 0, sector, sizeof(sector)), "simulate dirty volume");
	before = write_count;
	CHECK(dsu_hfs_prepare(data) && write_count == before, "dirty volume never reformatted");
	uint8_t alt[4096];
	CHECK(!dsu_map_read(data, trace_map, size - sizeof(alt), sizeof(alt), alt), "read alternate for repair");
	sector[DSU_HFS_HEADER + 3] ^= 1;
	CHECK(dsu_map_write(data, trace_map, 0, sector, sizeof(sector)), "damage version field");
	before = write_count;
	CHECK(dsu_hfs_prepare(data) && write_count == before + 1, "damaged primary rebuilt from the alternate");
	CHECK(!dsu_map_read(data, trace_map, 0, sizeof(sector), sector), "read rebuilt primary");
	CHECK(!memcmp(sector + DSU_HFS_HEADER, alt + DSU_HFS_ALT, 6) && !(sector[DSU_HFS_HEADER + 6] & 1) &&
	      !memcmp(sector + DSU_HFS_HEADER + 8, alt + DSU_HFS_ALT + 8, 504), "rebuilt primary is the alternate, marked dirty");
	memset(sector, 0, sizeof(sector));
	CHECK(dsu_map_write(data, trace_map, 0, sector, sizeof(sector)), "simulate loss of primary");
	before = write_count;
	CHECK(dsu_hfs_prepare(data) && write_count == before + 1, "lost primary rebuilt from the alternate");
	CHECK(!dsu_map_read(data, trace_map, 0, sizeof(sector), sector) && dsu_hfs_signature(sector + DSU_HFS_HEADER),
	      "lost primary readable again");
	sector[DSU_HFS_HEADER + 3] ^= 1;
	CHECK(dsu_map_write(data, trace_map, 0, sector, sizeof(sector)), "damage primary again");
	alt[DSU_HFS_ALT + 3] ^= 1;
	CHECK(dsu_map_write(data, trace_map, size - sizeof(alt), alt, sizeof(alt)), "damage alternate");
	before = write_count;
	CHECK(!dsu_hfs_prepare(data) && write_count == before, "both headers damaged: preserved");
	memset(sector, 0, sizeof(sector));
	CHECK(dsu_map_write(data, trace_map, 0, sector, sizeof(sector)), "lose primary with damaged alternate");
	before = write_count;
	CHECK(!dsu_hfs_prepare(data) && write_count == before, "damaged alternate alone prevents reformat");
	return failures ? 1 : 0;
}

static int
hfs_active_test(const char *file, const char *expect)
{
	efi_block_io *data = NULL;
	phone();
	metadata_file = fopen(file, "rb");
	if (!metadata_file || fseeko(metadata_file, 0, SEEK_END))
		return 2;
	off_t size = ftello(metadata_file);
	if (size <= 0 || size % 4096)
		return 2;
	metadata_media.last_block = size / 4096 - 1;

	int live = dsu_find_active(&data);
	if (strcmp(expect, "live") == 0) {
		CHECK(live && data == &userdata_io, "gsid path supplies the backing device");
		CHECK(dsu_maps.data.n == 1 && dsu_maps.data.extent[0].sector == 4096,
		      "only the active slot's data extent is published");
	} else {
		CHECK(!live && !dsu_maps.data.n, "no write map without a valid current installation");
		if (strcmp(expect, "stale") == 0)
			CHECK(dsu_find(&data) && dsu_maps.data.n, "raw scan can still find the deleted export");
	}
	CHECK(!write_count, "discovery is read-only");
	fclose(metadata_file);
	return failures ? 1 : 0;
}

static uint8_t super_bytes[64 * 1024];
static efi_block_media super_media = { .media_id = 11, .block_size = 4096, .last_block = sizeof(super_bytes) / 4096 - 1 };

static efi_status EFIAPI
super_read(struct efi_block_io *self, uint32_t media_id, uint64_t lba, uint64_t size, void *buffer)
{
	(void)self;
	if (media_id != 11 || size % 4096 || lba > super_media.last_block ||
	    size / 4096 > super_media.last_block + 1 - lba)
		return EFI_ERROR_BIT | 2;
	memcpy(buffer, super_bytes + lba * 4096, size);
	return 0;
}

static efi_block_io super_io = { .media = &super_media, .read_blocks = super_read };

static void
standalone_detection(void)
{
	efi_block_io *sys = NULL, *data = NULL;
	uint8_t block[4096];

	phone();
	CHECK(dsu_find_standalone(&sys, &data) == 0, "no super partition falls through");

	super_partition = &super_io;
	memset(super_bytes, 0, sizeof(super_bytes));
	CHECK(dsu_find_standalone(&sys, &data) == 0, "zeroed super falls through to DSU");
	CHECK(said[0] == 0, "no standalone log on non-APFS super");

	memcpy(super_bytes + 32, "NXSB", 4);
	super_bytes[4096] = 0xab;
	userdata_media.last_block = (8ULL << 20) / 4096 - 1;
	CHECK(dsu_find_standalone(&sys, &data) == 1, "APFS NXSB super detected");
	CHECK(sys == &super_io && data == &userdata_io, "system is super and data is userdata");
	CHECK(dsu_maps.system.n == 1 && dsu_maps.system.extent[0].sector == 0 &&
	      dsu_maps.system.bytes == sizeof(super_bytes), "system map covers super");
	CHECK(dsu_maps.data.n == 1 && dsu_maps.data.extent[0].sector == 0 &&
	      dsu_maps.data.bytes == (8ULL << 20), "data map covers userdata");
	CHECK(strstr(said, "standalone: APFS NXSB found on super (65536 bytes); userdata (8388608 bytes)") != NULL,
	      "standalone log: %s", said);
	CHECK(!EFI_ERROR(dsu_read(sys, 4096, 4096, block)) && block[0] == 0xab, "dsu_read reads from super");

	memset(stored, 0, sizeof(stored));
	write_count = 0;
	trace_map = &dsu_maps.data;
	CHECK(dsu_hfs_prepare(data) == 1 && write_count > 0, "wiped standalone userdata formatted as HFS+");
	unsigned before = write_count;
	CHECK(dsu_hfs_prepare(data) == 1 && write_count == before, "existing standalone HFS+ preserved");
	trace_map = NULL;

	userdata_partition = NULL;
	said[0] = 0;
	CHECK(dsu_find_standalone(&sys, &data) == 1 && sys == &super_io && data == NULL && dsu_maps.data.n == 0,
	      "standalone without userdata still exposes super");
	userdata_media.last_block = USERDATA_SECTORS / 8 - 1;
}

enum { STORAGE_BS = 4096, SYSTEM_START = 8, DATA_START = 32, DATA_BLOCKS = 2048,
       LUN_BLOCKS = DATA_START + DATA_BLOCKS + 8 };
static uint8_t storage_lun[LUN_BLOCKS][STORAGE_BS];
static uint64_t storage_ends[BLOCK_MAX_PARTS];
static efi_block_media storage_media[2];
static efi_block_io storage_io[2];

static efi_status EFIAPI
storage_read(efi_block_io *self, uint32_t id, uint64_t lba, uint64_t size, void *buf)
{
	if (lba >= LUN_BLOCKS - id || size / STORAGE_BS > LUN_BLOCKS - id - lba || size % STORAGE_BS)
		return EFI_ERROR_BIT | 2;
	memcpy(buf, storage_lun[id + lba], size);
	return 0;
}

static efi_status EFIAPI
storage_write(efi_block_io *self, uint32_t id, uint64_t lba, uint64_t size, void *buf)
{
	write_count++;
	if (id != DATA_START || lba >= DATA_BLOCKS || size / STORAGE_BS > DATA_BLOCKS - lba || size % STORAGE_BS) {
		written_outside++;
		return EFI_ERROR_BIT | 2;
	}
	memcpy(storage_lun[id + lba], buf, size);
	return 0;
}

static void
storage_entry(unsigned i, const char *name, uint64_t start, uint64_t end)
{
	uint8_t *entry = storage_lun[2] + 128 * i;
	entry[0] = 1;
	entry[16] = i + 1;
	put64(entry + 32, start);
	put64(entry + 40, end);
	for (unsigned j = 0; name[j]; j++)
		entry[56 + 2 * j] = name[j];
}

static void
storage_table(void)
{
	memset(&block_shared, 0, sizeof(block_shared));
	block_write_part = 0;
	said[0] = 0;
	const uint8_t *header = storage_lun[1];
	const uint64_t entries = dsu_u64(header + 72);
	const uint32_t count = dsu_u32(header + 80), size = dsu_u32(header + 84);
	for (unsigned i = 0; i < count; i++) {
		const unsigned offset = size * i;
		const uint8_t *entry = storage_lun[entries + offset / STORAGE_BS] + offset % STORAGE_BS;
		if (!entry[0])
			continue;

		unsigned idx = block_shared.parts++;
		struct loader_block_part *part = &block_shared.part[idx];
		for (unsigned j = 0; j < 35; j++)
			part->name[j] = entry[56 + 2 * j];
		part->start_lba = dsu_u64(entry + 32);
		storage_ends[idx] = dsu_u64(entry + 40);
		part->blocks = storage_ends[idx] - part->start_lba + 1;
		part->block_size = STORAGE_BS;
		storage_media[i] = (efi_block_media){.media_id = (uint32_t)part->start_lba, .logical = 1,
		    .block_size = STORAGE_BS, .last_block = part->blocks - 1};
		storage_io[i] = (efi_block_io){.media = &storage_media[i], .read_blocks = storage_read,
		    .write_blocks = storage_write, .flush_blocks = userdata_flush};
		block_bios[idx] = &storage_io[i];
	}
	block_shared.part[block_shared.parts++] = (struct loader_block_part){
	    .name = "unit0", .flags = BLOCK_PART_UNIT, .block_size = STORAGE_BS, .blocks = LUN_BLOCKS};
}

static void
storage_fixture(void)
{
	phone();
	metadata(metadata_bytes + 0x3000, "system_gsi", two, 2);
	memcpy(storage_lun[1], "EFI PART", 8);
	put64(storage_lun[1] + 72, 2);
	put32(storage_lun[1] + 80, 64);
	put32(storage_lun[1] + 84, 128);
	storage_entry(0, "hakios_system", SYSTEM_START, DATA_START - 1);
	storage_entry(1, "hakios_data", DATA_START, DATA_START + DATA_BLOCKS - 1);
	memcpy(storage_lun[SYSTEM_START] + 32, "NXSB", 4);
	put32(storage_lun[SYSTEM_START] + 36, STORAGE_BS);
	put64(storage_lun[SYSTEM_START] + 40, 16);
	storage_lun[SYSTEM_START + 1][0] = 0xab;
	block_write_requested = block_hfs_requested = 1;
}

static void
storage_hakios(void)
{
	storage_fixture();
	super_partition = &super_io;
	memcpy(super_bytes + 32, "NXSB", 4);
	storage_table();
	block_publish_storage(storage_ends);
	CHECK(block_shared.storage_backend == BLOCK_STORAGE_HAKIOS && block_dsu_part == 3 && block_data_part == 4 &&
	    block_bios[3] == &storage_io[0] && block_bios[4] == &storage_io[1],
	    "GPT pair wins over standalone and DSU");
	CHECK(strstr(said, "storage: hakios partitions system") && block_shared.data_writable && block_write_part == -1,
	    "GPT data is the sole write offer without dsudata args");
	CHECK(write_count && !written_outside && !memcmp(storage_lun[DATA_START] + 1024, "HX", 2),
	    "first boot provisions HFS+ in GPT data");
	ask_data(3, BLOCK_OP_READ, 1, 1);
	CHECK(!block_shared.answer.status && block_dma_buffer[0] == 0xab && block_shared.part[3].blocks == 16,
	    "system alias reads the raw APFS container");
	ask_data(4, BLOCK_OP_WRITE, DATA_BLOCKS - 1, 1);
	CHECK(!block_shared.answer.status && !written_outside, "last data block is writable");
	unsigned before = write_count;
	ask_data(4, BLOCK_OP_WRITE, DATA_BLOCKS - 1, 2);
	CHECK(block_shared.answer.status, "cross-end data write failed");
	ask_data(4, BLOCK_OP_WRITE, UINT64_MAX, 1);
	CHECK(block_shared.answer.status, "overflowing data write failed");
	for (unsigned i = 0; i < 4; i++) {
		ask_data(i, BLOCK_OP_WRITE, 0, 1);
		CHECK(block_shared.answer.status, "raw partition, LUN and system alias writes refused");
	}
	CHECK(write_count == before && !written_outside, "forbidden writes never reach Block I/O");
	storage_table();
	block_publish_storage(storage_ends);
	CHECK(write_count == before && block_shared.data_writable, "subsequent boot preserves HFS+");
	block_write_requested = 0;
	storage_table();
	block_publish_storage(storage_ends);
	CHECK(block_data_part >= 0 && !block_shared.data_writable && write_count == before,
	    "read-only boot exposes data without provisioning");
}

static void
storage_qcom_lun0(void)
{
	static const uint8_t lun0[] = { 1, 4, 20, 0, 0xc1, 0x45, 0x08, 0x86, 0x09, 0xbe, 0x55, 0x43, 0x8b, 0xc1, 0x30,
		0xd6, 0x4f, 0xf8, 0xe6, 0x3a };
	static const uint8_t lun1[] = { 1, 4, 20, 0, 0x77, 0xd4, 0x90, 0x8d, 0xa3, 0x39, 0x38, 0x4a, 0xab, 0x9e, 0x58,
		0x6f, 0xf6, 0x9e, 0xd0, 0x51 };
	CHECK(block_path_is_lun0(lun0, sizeof(lun0)) && !block_path_is_lun0(lun1, sizeof(lun1)) &&
	    !block_path_is_lun0(lun0, sizeof(lun0) - 1), "LUN0 is known by its Qualcomm GUID");
	storage_fixture();
	storage_table();
	for (unsigned i = 0; i < block_shared.parts; i++)
		block_shared.part[i].lun = 0xff;
	block_lun0_unit = 0;
	block_publish_storage(storage_ends);
	CHECK(block_shared.storage_backend == BLOCK_STORAGE_HAKIOS && block_shared.data_writable && !written_outside,
	    "GPT pair is found when firmware gives no LUN number: %s", said);
	storage_table();
	for (unsigned i = 0; i < block_shared.parts; i++)
		block_shared.part[i].lun = 0xff;
	block_lun0_unit = 3;
	block_publish_storage(storage_ends);
	CHECK(!block_shared.storage_backend, "GPT pair on another LUN is not used");
}

static void
storage_expect_dsu(const char *reason)
{
	block_publish_storage(storage_ends);
	CHECK(!block_shared.storage_backend && block_dsu_part >= 0 && block_bios[block_dsu_part] == &userdata_io,
	    "unusable GPT pair falls back to DSU");
	CHECK(strstr(said, reason) && strstr(said, "storage: DSU system") && !write_count,
	    "DSU fallback reason and selection logged: %s", said);
}

static void
storage_incomplete(void)
{
	storage_fixture();
	storage_lun[2][128] = 0;
	storage_table();
	storage_expect_dsu("missing hakios_data on LUN0");
	storage_lun[2][128] = 1;
	storage_lun[2][0] = 0;
	storage_table();
	storage_expect_dsu("missing hakios_system on LUN0");
	storage_lun[2][0] = 1;
	storage_table();
	block_shared.part[1].lun = 1;
	storage_expect_dsu("missing hakios_data on LUN0");
	storage_entry(1, "hakios_data_a", DATA_START, DATA_START + DATA_BLOCKS - 1);
	storage_table();
	storage_expect_dsu("missing hakios_data on LUN0");

	super_partition = &super_io;
	memcpy(super_bytes + 32, "NXSB", 4);
	block_write_requested = 0;
	storage_table();
	block_publish_storage(storage_ends);
	CHECK(block_shared.storage_backend == BLOCK_STORAGE_STANDALONE && block_bios[block_dsu_part] == &super_io &&
	    block_data_part >= 0 && block_bios[block_data_part] == &userdata_io && !write_count,
	    "standalone precedes DSU when the GPT pair is unavailable");
}

static void
storage_wrong_sizes(void)
{
	storage_fixture();
	storage_entry(1, "hakios_data", DATA_START, DATA_START + DATA_BLOCKS - 2);
	storage_table();
	storage_expect_dsu("invalid GPT geometry or data size");
	storage_entry(1, "hakios_data", DATA_START, LUN_BLOCKS - 1);
	storage_table();
	storage_expect_dsu("invalid GPT geometry or data size");
	storage_entry(1, "hakios_data", DATA_START - 1, DATA_START + DATA_BLOCKS - 1);
	storage_table();
	storage_expect_dsu("invalid GPT geometry or data size");
	storage_entry(1, "hakios_data", DATA_START, DATA_START + DATA_BLOCKS - 1);
	storage_table();
	storage_media[1].last_block++;
	storage_expect_dsu("invalid GPT geometry or data size");
	storage_table();
	storage_media[1].block_size = block_shared.part[1].block_size = 512;
	storage_expect_dsu("invalid GPT geometry or data size");
	storage_table();
	put64(storage_lun[SYSTEM_START] + 40, DATA_START - SYSTEM_START + 1);
	storage_expect_dsu("APFS container size invalid");
}

int
main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void);
	} scenarios[] = {
	    {"storage_hakios", storage_hakios},
	    {"storage_qcom_lun0", storage_qcom_lun0},
	    {"storage_incomplete", storage_incomplete},
	    {"storage_wrong_sizes", storage_wrong_sizes},
	    {"standalone_detection", standalone_detection},
	    {"damaged_candidates", damaged_candidates},
#ifdef DSU_HEAD_REFERENCE
	    {"head_compatibility", head_compatibility},
#endif
	    {"mailbox_confinement", mailbox_confinement},
	    {"hostile_dual_maps", hostile_dual_maps},
	    {"data_confinement", data_confinement},
	    {"extents_are_taken", extents_are_taken},
	    {"another_name", another_name},
	    {"outside_userdata", outside_userdata},
	    {"not_of_the_shape_known", not_of_the_shape_known},
	    {"found_on_the_phone", found_on_the_phone},
	    {"copies", copies},
	    {"read_through_extents", read_through_extents},
	    {"written_through_extents", written_through_extents},
	    {"only_inside_the_image", only_inside_the_image},
	    {"not_written_is_said", not_written_is_said},
	    {"long_patch", long_patch},
	};

	if (argc == 4 && !strcmp(argv[1], "--hfs-active"))
		return hfs_active_test(argv[2], argv[3]);
	if (argc == 5 && !strcmp(argv[1], "--hfs-auto"))
		return hfs_format_test(argv[2], strtoull(argv[3], NULL, 10), !strcmp(argv[4], "ext4"), NULL);
	if (argc == 5 && !strcmp(argv[1], "--hfs-compact"))
		return hfs_format_test(argv[2], strtoull(argv[3], NULL, 10), true, argv[4]);
	if (argc == 3 && !strcmp(argv[1], "--hfs-format-identity"))
		return hfs_format_test(NULL, strtoull(argv[2], NULL, 10), false, NULL);
	if (argc == 2 && !strcmp(argv[1], "--hfs-id"))
		return hfs_package_test(NULL);
	if (argc == 3 && !strcmp(argv[1], "--hfs-install"))
		return hfs_package_test(argv[2]);
	if(argc==3 && !strcmp(argv[1],"--export-fixture")) {
		unsigned n=metadata(copy,"system_gsi",two,2);
		FILE *f=fopen(argv[2],"wb"); if(!f) return 2;
		if(fwrite(copy,1,n,f)!=n || fclose(f)) return 2;
		if(!dsu_parse(copy,n,USERDATA_SECTORS)) return 2;
		for(unsigned i=0;i<32;i++) printf("%02x",dsu_maps.identity[i]);
		puts(""); return 0;
	}
	if (argc < 2) {
		for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
			printf("%s\n", scenarios[i].name);
		}
		return 0;
	}
	for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
		if (strcmp(argv[1], scenarios[i].name) == 0) {
			scenarios[i].run();
			fprintf(stderr, "%-30s %s\n", argv[1], failures ? "FAILED" : "ok");
			return failures ? 1 : 0;
		}
	}
	fprintf(stderr, "no scenario %s\n", argv[1]);
	return 2;
}
