#include "../refind/hakios_core.h"

static uint64_t
esp_file_size(efi_file *file)
{
	static const efi_guid info_guid = EFI_FILE_INFO_GUID;
	uint8_t info_buf[256];
	uint64_t info_sz = sizeof(info_buf);
	if (!EFI_ERROR(file->get_info(file, &info_guid, &info_sz, info_buf)) && info_sz >= 16) {
		return hakios_rd64(info_buf + 8);
	}
	if (!EFI_ERROR(file->set_position(file, 0xffffffffffffffffULL))) {
		uint64_t pos = 0;
		if (!EFI_ERROR(file->get_position(file, &pos))) {
			file->set_position(file, 0);
			return pos;
		}
	}
	return 0;
}

static int
esp_try_open_in_volume(efi_file *root, const char16 *const *dirs, unsigned ndirs,
                       efi_file **out_file, char16 *out_dir, unsigned out_dir_chars)
{
	static const char16 leaf[] = u"hakios.xnup";
	char16 path[256];
	for (unsigned i = 0; i < ndirs; i++) {
		if (!dirs[i] || dirs[i][0] == 0) {
			continue;
		}
		if (!hakios_join_path16(dirs[i], leaf, path, sizeof(path) / sizeof(path[0]))) {
			continue;
		}
		efi_file *f = NULL;
		if (!EFI_ERROR(root->open(root, &f, path, EFI_FILE_MODE_READ, 0)) && f != NULL) {
			*out_file = f;
			unsigned k = 0;
			while (dirs[i][k] && k + 1 < out_dir_chars) {
				out_dir[k] = dirs[i][k];
				k++;
			}
			out_dir[k] = 0;
			return 1;
		}
	}
	return 0;
}

static int
esp_open_xnup(efi_file **out_root, efi_file **out_file, char16 *out_dir, unsigned out_dir_chars)
{
	static const efi_guid li_guid = EFI_LOADED_IMAGE_GUID;
	static const efi_guid fs_guid = EFI_SIMPLE_FS_GUID;
	static const char16 default_dir[] = u"\\EFI\\HakiOS\\";
	static const char16 root_dir[] = u"\\";
	char16 self_dir[192];
	self_dir[0] = 0;

	efi_loaded_image *li = NULL;
	if (!EFI_ERROR(BS->handle_protocol(IMAGE, &li_guid, (void **)&li)) && li != NULL && li->file_path != NULL) {
		hakios_dir_from_device_path((const uint8_t *)li->file_path, 1024, self_dir,
		                            sizeof(self_dir) / sizeof(self_dir[0]));
	}

	const char16 *dirs[3];
	unsigned ndirs = 0;
	if (self_dir[0] != 0) {
		dirs[ndirs++] = self_dir;
	}
	dirs[ndirs++] = default_dir;
	dirs[ndirs++] = root_dir;

	if (li != NULL && li->device_handle != NULL) {
		efi_simple_fs *fs = NULL;
		if (!EFI_ERROR(BS->handle_protocol(li->device_handle, &fs_guid, (void **)&fs)) && fs != NULL) {
			efi_file *root = NULL, *file = NULL;
			if (!EFI_ERROR(fs->open_volume(fs, &root)) && root != NULL) {
				if (esp_try_open_in_volume(root, dirs, ndirs, &file, out_dir, out_dir_chars)) {
					*out_root = root;
					*out_file = file;
					return 1;
				}
				root->close(root);
			}
		}
	}

	uint64_t count = 0;
	efi_handle *handles = NULL;
	if (EFI_ERROR(BS->locate_handle_buffer(ByProtocol, &fs_guid, NULL, &count, &handles)) || handles == NULL) {
		return 0;
	}
	for (uint64_t i = 0; i < count; i++) {
		efi_simple_fs *fs = NULL;
		if (EFI_ERROR(BS->handle_protocol(handles[i], &fs_guid, (void **)&fs)) || fs == NULL) {
			continue;
		}
		efi_file *root = NULL, *file = NULL;
		if (EFI_ERROR(fs->open_volume(fs, &root)) || root == NULL) {
			continue;
		}
		if (esp_try_open_in_volume(root, dirs, ndirs, &file, out_dir, out_dir_chars)) {
			BS->free_pool(handles);
			*out_root = root;
			*out_file = file;
			return 1;
		}
		root->close(root);
	}
	BS->free_pool(handles);
	return 0;
}

static int
esp_load_payload(void)
{
	efi_file *root = NULL, *file = NULL;
	char16 dir[192];
	dir[0] = 0;

	if (!esp_open_xnup(&root, &file, dir, sizeof(dir) / sizeof(dir[0]))) {
		return 0;
	}
	uint64_t size = esp_file_size(file);
	if (size < 32 || size > PAYLOAD_MAX_SIZE) {
		print("esp: invalid hakios.xnup size %x\n", size);
		file->close(file);
		root->close(root);
		return 0;
	}

	uint64_t at = (PLAT && PLAT->payload_area) ? PLAT->payload_area : HAKIOS_PREFERRED_PAYLOAD;
	efi_status s = BS->allocate_pages(AllocateAddress, EfiLoaderData, PAYLOAD_MAX_SIZE >> 12, &at);
	if (EFI_ERROR(s)) {
		uint64_t extra = 4;
		at = 0xefffffffULL;
		s = BS->allocate_pages(AllocateMaxAddress, EfiLoaderData, (PAYLOAD_MAX_SIZE >> 12) + extra, &at);
		if (EFI_ERROR(s)) {
			s = BS->allocate_pages(AllocateAnyPages, EfiLoaderData, (PAYLOAD_MAX_SIZE >> 12) + extra, &at);
		}
		if (EFI_ERROR(s)) {
			print("esp: payload allocation failed: %x\n", s);
			file->close(file);
			root->close(root);
			return 0;
		}
		uint64_t aligned = (at + 0x3fffULL) & ~0x3fffULL;
		uint64_t lead = (aligned - at) >> 12;
		uint64_t tail = extra - lead;
		if (lead) {
			BS->free_pages(at, lead);
		}
		if (tail) {
			BS->free_pages(aligned + PAYLOAD_MAX_SIZE, tail);
		}
		at = aligned;
	}

	uint8_t *dst = (uint8_t *)(uintptr_t)at;
	memset(dst, 0, PAYLOAD_MAX_SIZE);
	uint64_t rem = size, off = 0;
	while (rem > 0) {
		uint64_t chunk = rem > (4ULL << 20) ? (4ULL << 20) : rem;
		s = file->read(file, &chunk, dst + off);
		if (EFI_ERROR(s) || chunk == 0) {
			print("esp: hakios.xnup read failed: %x\n", s);
			BS->free_pages(at, PAYLOAD_MAX_SIZE >> 12);
			file->close(file);
			root->close(root);
			return 0;
		}
		off += chunk;
		rem -= chunk;
	}
	file->close(file);

	if (!hakios_xnup_validate(dst, (size_t)size, NULL)) {
		print("esp: invalid XNUP header\n");
		BS->free_pages(at, PAYLOAD_MAX_SIZE >> 12);
		root->close(root);
		return 0;
	}

	static const char16 cmd_leaf[] = u"cmdline.txt";
	char16 cmd_path[256];
	if (hakios_join_path16(dir, cmd_leaf, cmd_path, sizeof(cmd_path) / sizeof(cmd_path[0]))) {
		efi_file *cf = NULL;
		if (!EFI_ERROR(root->open(root, &cf, cmd_path, EFI_FILE_MODE_READ, 0)) && cf != NULL) {
			uint8_t cbuf[HAKIOS_CMDLINE_MAX + 1];
			memset(cbuf, 0, sizeof(cbuf));
			uint64_t crd = HAKIOS_CMDLINE_MAX;
			if (!EFI_ERROR(cf->read(cf, &crd, cbuf)) && crd > 0) {
				hakios_xnup_apply_cmdline(dst, PAYLOAD_MAX_SIZE, cbuf, (size_t)crd);
			}
			cf->close(cf);
		}
	}
	root->close(root);

	payload_at = at;
	charger_live_poll = 0;
	print("esp: loaded hakios.xnup (%d bytes) at %x\n", size, payload_at);
	return 1;
}
