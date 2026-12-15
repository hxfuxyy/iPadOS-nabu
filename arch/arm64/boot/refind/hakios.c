#include "hakios_core.h"

typedef uint64_t UINT64;
typedef uint32_t UINT32;
typedef uint16_t UINT16;
typedef uint8_t  UINT8;
typedef uint16_t CHAR16;
typedef uint64_t UINTN;
typedef uint64_t EFI_STATUS;
typedef uint64_t EFI_PHYSICAL_ADDRESS;
typedef void    *EFI_HANDLE;

#define EFI_SUCCESS               0ULL
#define EFI_ERROR(s)              (((s) >> 63) != 0)
#define EFI_LOAD_ERROR            (0x8000000000000001ULL)
#define EFI_NOT_FOUND             (0x800000000000000EULL)

#define AllocateAnyPages          0
#define AllocateMaxAddress        1
#define AllocateAddress           2
#define EfiLoaderData             2

#define EFI_FILE_MODE_READ        0x0000000000000001ULL

typedef struct {
	UINT32 Data1;
	UINT16 Data2;
	UINT16 Data3;
	UINT8  Data4[8];
} EFI_GUID;

typedef struct {
	UINT64 Signature;
	UINT32 Revision;
	UINT32 HeaderSize;
	UINT32 CRC32;
	UINT32 Reserved;
} EFI_TABLE_HEADER;

typedef struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
	void *Reset;
	EFI_STATUS (*OutputString)(struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, const CHAR16 *String);
} EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;

typedef struct {
	EFI_TABLE_HEADER Hdr;
	void *RaiseTPL;
	void *RestoreTPL;
	EFI_STATUS (*AllocatePages)(int Type, int MemoryType, UINTN Pages, EFI_PHYSICAL_ADDRESS *Memory);
	EFI_STATUS (*FreePages)(EFI_PHYSICAL_ADDRESS Memory, UINTN Pages);
	void *GetMemoryMap;
	EFI_STATUS (*AllocatePool)(int PoolType, UINTN Size, void **Buffer);
	EFI_STATUS (*FreePool)(void *Buffer);
	void *CreateEvent;
	void *SetTimer;
	void *WaitForEvent;
	void *SignalEvent;
	void *CloseEvent;
	void *CheckEvent;
	void *InstallProtocolInterface;
	void *ReinstallProtocolInterface;
	void *UninstallProtocolInterface;
	EFI_STATUS (*HandleProtocol)(EFI_HANDLE Handle, const EFI_GUID *Protocol, void **Interface);
	void *Reserved;
	void *RegisterProtocolNotify;
	void *LocateHandle;
	void *LocateDevicePath;
	void *InstallConfigurationTable;
	EFI_STATUS (*LoadImage)(UINT8 BootPolicy, EFI_HANDLE ParentImageHandle, void *DevicePath,
	                        void *SourceBuffer, UINTN SourceSize, EFI_HANDLE *ImageHandle);
	EFI_STATUS (*StartImage)(EFI_HANDLE ImageHandle, UINTN *ExitDataSize, CHAR16 **ExitData);
	void *Exit;
	EFI_STATUS (*UnloadImage)(EFI_HANDLE ImageHandle);
	void *ExitBootServices;
	void *GetNextMonotonicCount;
	EFI_STATUS (*Stall)(UINTN Microseconds);
	EFI_STATUS (*SetWatchdogTimer)(UINTN Timeout, UINT64 WatchdogCode, UINTN DataSize, CHAR16 *Data);
	void *ConnectController;
	void *DisconnectController;
	void *OpenProtocol;
	void *CloseProtocol;
	void *OpenProtocolInformation;
	void *ProtocolsPerHandle;
	EFI_STATUS (*LocateHandleBuffer)(int SearchType, const EFI_GUID *Protocol, void *SearchKey,
	                                 UINTN *NoHandles, EFI_HANDLE **Buffer);
	EFI_STATUS (*LocateProtocol)(const EFI_GUID *Protocol, void *Registration, void **Interface);
} EFI_BOOT_SERVICES;

typedef struct {
	EFI_TABLE_HEADER                 Hdr;
	CHAR16                          *FirmwareVendor;
	UINT32                           FirmwareRevision;
	UINT32                           _Pad;
	EFI_HANDLE                       ConsoleInHandle;
	void                            *ConIn;
	EFI_HANDLE                       ConsoleOutHandle;
	EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut;
	EFI_HANDLE                       StandardErrorHandle;
	EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *StdErr;
	void                            *RuntimeServices;
	EFI_BOOT_SERVICES               *BootServices;
} EFI_SYSTEM_TABLE;

typedef struct {
	UINT32            Revision;
	EFI_HANDLE        ParentHandle;
	EFI_SYSTEM_TABLE *SystemTable;
	EFI_HANDLE        DeviceHandle;
	void             *FilePath;
	void             *Reserved;
	UINT32            LoadOptionsSize;
	void             *LoadOptions;
	void             *ImageBase;
	UINT64            ImageSize;
	int               ImageCodeType;
	int               ImageDataType;
	void             *Unload;
} EFI_LOADED_IMAGE_PROTOCOL;

typedef struct _EFI_FILE_PROTOCOL {
	UINT64 Revision;
	EFI_STATUS (*Open)(struct _EFI_FILE_PROTOCOL *This, struct _EFI_FILE_PROTOCOL **NewHandle,
	                   const CHAR16 *FileName, UINT64 OpenMode, UINT64 Attributes);
	EFI_STATUS (*Close)(struct _EFI_FILE_PROTOCOL *This);
	void *Delete;
	EFI_STATUS (*Read)(struct _EFI_FILE_PROTOCOL *This, UINTN *BufferSize, void *Buffer);
	void *Write;
	EFI_STATUS (*GetPosition)(struct _EFI_FILE_PROTOCOL *This, UINT64 *Position);
	EFI_STATUS (*SetPosition)(struct _EFI_FILE_PROTOCOL *This, UINT64 Position);
	EFI_STATUS (*GetInfo)(struct _EFI_FILE_PROTOCOL *This, const EFI_GUID *InformationType,
	                      UINTN *BufferSize, void *Buffer);
} EFI_FILE_PROTOCOL;

typedef struct _EFI_SIMPLE_FILE_SYSTEM_PROTOCOL {
	UINT64 Revision;
	EFI_STATUS (*OpenVolume)(struct _EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *This, EFI_FILE_PROTOCOL **Root);
} EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;

typedef struct {
	UINT32 Version;
	UINT32 HorizontalResolution;
	UINT32 VerticalResolution;
	int    PixelFormat;
	UINT32 PixelInformation[4];
	UINT32 PixelsPerScanLine;
} EFI_GRAPHICS_OUTPUT_MODE_INFORMATION;

typedef struct {
	UINT32                                MaxMode;
	UINT32                                Mode;
	EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info;
	UINTN                                 SizeOfInfo;
	EFI_PHYSICAL_ADDRESS                  FrameBufferBase;
	UINTN                                 FrameBufferSize;
} EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE;

typedef struct {
	void *QueryMode;
	void *SetMode;
	void *Blt;
	EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *Mode;
} EFI_GRAPHICS_OUTPUT_PROTOCOL;

typedef struct _GOP_ROTATE_PROTOCOL {
	EFI_STATUS (*GetRotation)(struct _GOP_ROTATE_PROTOCOL *This, UINT32 *Rotation);
	EFI_STATUS (*SetRotation)(struct _GOP_ROTATE_PROTOCOL *This, UINT32 Rotation);
} GOP_ROTATE_PROTOCOL;

static const EFI_GUID kLoadedImageGuid =
	{ 0x5B1B31A1, 0x9562, 0x11D2, { 0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B } };
static const EFI_GUID kSimpleFsGuid =
	{ 0x964E5B22, 0x6459, 0x11D2, { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B } };
static const EFI_GUID kFileInfoGuid =
	{ 0x09576E92, 0x6D3F, 0x11D2, { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B } };
static const EFI_GUID kGopGuid =
	{ 0x9042A9DE, 0x23DC, 0x4A38, { 0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A } };
static const EFI_GUID kGopRotateGuid =
	{ 0xDA62085C, 0x96E4, 0x4345, { 0xA3, 0xB0, 0x98, 0x89, 0xDA, 0xF3, 0x16, 0xB7 } };

EFI_STATUS efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable);
__attribute__((used)) static void *volatile kRelocAnchor = (void *)&efi_main;

#define PAYLOAD_WINDOW_PAGES   (HAKIOS_PAYLOAD_WINDOW_SIZE >> 12)
#define LOADER_MIN_SIZE        4096ULL

static void
con_print(EFI_SYSTEM_TABLE *st, const CHAR16 *msg)
{
	if (st && st->ConOut && st->ConOut->OutputString) {
		st->ConOut->OutputString(st->ConOut, msg);
	}
}

static void
fb_clear(EFI_GRAPHICS_OUTPUT_PROTOCOL *gop, UINT32 color)
{
	if (!gop || !gop->Mode || !gop->Mode->Info || !gop->Mode->FrameBufferBase) {
		return;
	}
	UINT32 *fb = (UINT32 *)(UINTN)gop->Mode->FrameBufferBase;
	UINTN count = (UINTN)gop->Mode->Info->PixelsPerScanLine * (UINTN)gop->Mode->Info->VerticalResolution;
	for (UINTN i = 0; i < count; i++) {
		fb[i] = color;
	}
}

static void
fb_progress(EFI_GRAPHICS_OUTPUT_PROTOCOL *gop, UINTN done, UINTN total, UINT32 fg)
{
	if (!gop || !gop->Mode || !gop->Mode->Info || !gop->Mode->FrameBufferBase || total == 0) {
		return;
	}
	UINT32 w = gop->Mode->Info->HorizontalResolution;
	UINT32 h = gop->Mode->Info->VerticalResolution;
	UINT32 stride = gop->Mode->Info->PixelsPerScanLine;
	if (w < 200 || h < 200) {
		return;
	}
	UINT32 bar_w = w / 2;
	UINT32 bar_h = 8;
	UINT32 x0 = (w - bar_w) / 2;
	UINT32 y0 = (h * 3) / 4;
	UINT32 filled = (UINT32)((done * (UINTN)bar_w) / total);
	if (filled > bar_w) {
		filled = bar_w;
	}
	UINT32 *fb = (UINT32 *)(UINTN)gop->Mode->FrameBufferBase;
	for (UINT32 y = 0; y < bar_h; y++) {
		UINT32 *row = fb + (UINTN)(y0 + y) * stride + x0;
		for (UINT32 x = 0; x < bar_w; x++) {
			row[x] = (x < filled) ? fg : 0x00222222U;
		}
	}
}

static EFI_STATUS
allocate_payload_window(EFI_BOOT_SERVICES *bs, EFI_PHYSICAL_ADDRESS *out_pa)
{
	EFI_PHYSICAL_ADDRESS pa = HAKIOS_PREFERRED_PAYLOAD;
	EFI_STATUS st = bs->AllocatePages(AllocateAddress, EfiLoaderData, PAYLOAD_WINDOW_PAGES, &pa);
	if (!EFI_ERROR(st)) {
		*out_pa = pa;
		return EFI_SUCCESS;
	}

	UINTN extra = 4;
	pa = 0xefffffffULL;
	st = bs->AllocatePages(AllocateMaxAddress, EfiLoaderData, PAYLOAD_WINDOW_PAGES + extra, &pa);
	if (EFI_ERROR(st)) {
		st = bs->AllocatePages(AllocateAnyPages, EfiLoaderData, PAYLOAD_WINDOW_PAGES + extra, &pa);
		if (EFI_ERROR(st)) {
			return st;
		}
	}
	EFI_PHYSICAL_ADDRESS aligned = (pa + 0x3fffULL) & ~0x3fffULL;
	if (aligned == HAKIOS_DEFAULT_PAYLOAD_PA) {
		if (aligned + 0x4000ULL + HAKIOS_PAYLOAD_WINDOW_SIZE <= pa + (PAYLOAD_WINDOW_PAGES + extra) * 4096ULL) {
			aligned += 0x4000ULL;
		} else {
			bs->FreePages(pa, PAYLOAD_WINDOW_PAGES + extra);
			return EFI_LOAD_ERROR;
		}
	}
	UINTN lead_pages = (UINTN)((aligned - pa) >> 12);
	UINTN tail_pages = extra - lead_pages;
	if (lead_pages) {
		bs->FreePages(pa, lead_pages);
	}
	if (tail_pages) {
		bs->FreePages(aligned + HAKIOS_PAYLOAD_WINDOW_SIZE, tail_pages);
	}
	*out_pa = aligned;
	return EFI_SUCCESS;
}

static int
try_open_in_volume(EFI_FILE_PROTOCOL *root, const CHAR16 *const *dirs, UINTN ndirs,
                   EFI_FILE_PROTOCOL **out_xnup, CHAR16 *out_dir, UINTN out_dir_chars)
{
	static const CHAR16 kLeaf[] = u"hakios.xnup";
	CHAR16 path[256];
	for (UINTN i = 0; i < ndirs; i++) {
		if (!dirs[i] || dirs[i][0] == 0) {
			continue;
		}
		if (!hakios_join_path16(dirs[i], kLeaf, path, sizeof(path) / sizeof(path[0]))) {
			continue;
		}
		EFI_FILE_PROTOCOL *file = 0;
		if (!EFI_ERROR(root->Open(root, &file, path, EFI_FILE_MODE_READ, 0)) && file) {
			*out_xnup = file;
			UINTN k = 0;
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

static EFI_STATUS
open_xnup_volume(EFI_HANDLE image_handle, EFI_BOOT_SERVICES *bs,
                 EFI_FILE_PROTOCOL **out_root, EFI_FILE_PROTOCOL **out_xnup,
                 CHAR16 *out_dir, UINTN out_dir_chars)
{
	static const CHAR16 kDefaultDir[] = u"\\EFI\\HakiOS\\";
	static const CHAR16 kRootDir[] = u"\\";
	CHAR16 self_dir[192];
	self_dir[0] = 0;

	EFI_LOADED_IMAGE_PROTOCOL *li = 0;
	if (!EFI_ERROR(bs->HandleProtocol(image_handle, &kLoadedImageGuid, (void **)&li)) && li) {
		if (li->FilePath) {
			hakios_dir_from_device_path((const uint8_t *)li->FilePath, 1024, self_dir,
			                            sizeof(self_dir) / sizeof(self_dir[0]));
		}
	}

	const CHAR16 *dirs[3];
	UINTN ndirs = 0;
	if (self_dir[0] != 0) {
		dirs[ndirs++] = self_dir;
	}
	dirs[ndirs++] = kDefaultDir;
	dirs[ndirs++] = kRootDir;

	if (li && li->DeviceHandle) {
		EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = 0;
		if (!EFI_ERROR(bs->HandleProtocol(li->DeviceHandle, &kSimpleFsGuid, (void **)&fs)) && fs) {
			EFI_FILE_PROTOCOL *root = 0, *file = 0;
			if (!EFI_ERROR(fs->OpenVolume(fs, &root)) && root) {
				if (try_open_in_volume(root, dirs, ndirs, &file, out_dir, out_dir_chars)) {
					*out_root = root;
					*out_xnup = file;
					return EFI_SUCCESS;
				}
				root->Close(root);
			}
		}
	}

	UINTN count = 0;
	EFI_HANDLE *handles = 0;
	EFI_STATUS st = bs->LocateHandleBuffer(2, &kSimpleFsGuid, 0, &count, &handles);
	if (EFI_ERROR(st) || !handles) {
		return EFI_NOT_FOUND;
	}
	for (UINTN i = 0; i < count; i++) {
		EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = 0;
		if (EFI_ERROR(bs->HandleProtocol(handles[i], &kSimpleFsGuid, (void **)&fs)) || !fs) {
			continue;
		}
		EFI_FILE_PROTOCOL *root = 0, *file = 0;
		if (EFI_ERROR(fs->OpenVolume(fs, &root)) || !root) {
			continue;
		}
		if (try_open_in_volume(root, dirs, ndirs, &file, out_dir, out_dir_chars)) {
			bs->FreePool(handles);
			*out_root = root;
			*out_xnup = file;
			return EFI_SUCCESS;
		}
		root->Close(root);
	}
	bs->FreePool(handles);
	return EFI_NOT_FOUND;
}

static UINT64
get_file_size(EFI_FILE_PROTOCOL *file)
{
	UINT8 info_buf[256];
	UINTN info_sz = sizeof(info_buf);
	if (!EFI_ERROR(file->GetInfo(file, &kFileInfoGuid, &info_sz, info_buf)) && info_sz >= 16) {
		return hakios_rd64(info_buf + 8);
	}
	if (!EFI_ERROR(file->SetPosition(file, 0xffffffffffffffffULL))) {
		UINT64 pos = 0;
		if (!EFI_ERROR(file->GetPosition(file, &pos))) {
			file->SetPosition(file, 0);
			return pos;
		}
	}
	return 0;
}

static void
maybe_apply_cmdline_override(EFI_FILE_PROTOCOL *root, const CHAR16 *dir, UINT8 *xnup)
{
	static const CHAR16 kCmdLeaf[] = u"cmdline.txt";
	CHAR16 cmd_path[256];
	if (!hakios_join_path16(dir, kCmdLeaf, cmd_path, sizeof(cmd_path) / sizeof(cmd_path[0]))) {
		return;
	}
	EFI_FILE_PROTOCOL *cf = 0;
	if (EFI_ERROR(root->Open(root, &cf, cmd_path, EFI_FILE_MODE_READ, 0)) || !cf) {
		return;
	}
	UINT8 buf[HAKIOS_CMDLINE_MAX + 1];
	hakios_mem_zero(buf, sizeof(buf));
	UINTN rd = HAKIOS_CMDLINE_MAX;
	EFI_STATUS st = cf->Read(cf, &rd, buf);
	cf->Close(cf);
	if (EFI_ERROR(st) || rd == 0) {
		return;
	}
	hakios_xnup_apply_cmdline(xnup, HAKIOS_PAYLOAD_WINDOW_SIZE, buf, (size_t)rd);
}

EFI_STATUS
efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable)
{
	EFI_BOOT_SERVICES *bs = SystemTable->BootServices;
	bs->SetWatchdogTimer(0, 0, 0, 0);

	GOP_ROTATE_PROTOCOL *rot = 0;
	UINT32 saved_rot = 0;
	int had_rot = 0;
	if (!EFI_ERROR(bs->LocateProtocol(&kGopRotateGuid, 0, (void **)&rot)) && rot) {
		if (!EFI_ERROR(rot->GetRotation(rot, &saved_rot))) {
			had_rot = 1;
		}
		rot->SetRotation(rot, 0);
	}

	EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = 0;
	bs->LocateProtocol(&kGopGuid, 0, (void **)&gop);
	fb_clear(gop, 0x00000000U);

	EFI_FILE_PROTOCOL *root = 0, *xnup_file = 0;
	CHAR16 xnup_dir[192];
	xnup_dir[0] = 0;
	const CHAR16 *err_msg = u"HakiOS: hakios.xnup not found\r\n";
	EFI_STATUS st = open_xnup_volume(ImageHandle, bs, &root, &xnup_file, xnup_dir,
	                                 sizeof(xnup_dir) / sizeof(xnup_dir[0]));
	if (EFI_ERROR(st)) {
		goto fail;
	}

	UINT64 file_size = get_file_size(xnup_file);
	if (file_size < 32ULL + LOADER_MIN_SIZE || file_size > HAKIOS_PAYLOAD_WINDOW_SIZE) {
		err_msg = u"HakiOS: invalid hakios.xnup size\r\n";
		st = EFI_LOAD_ERROR;
		goto fail_close;
	}

	EFI_PHYSICAL_ADDRESS payload_pa = 0;
	st = allocate_payload_window(bs, &payload_pa);
	if (EFI_ERROR(st)) {
		err_msg = u"HakiOS: failed to allocate payload memory\r\n";
		goto fail_close;
	}

	UINT8 *payload = (UINT8 *)(UINTN)payload_pa;
	hakios_mem_zero(payload, HAKIOS_PAYLOAD_WINDOW_SIZE);

	UINTN remaining = (UINTN)file_size;
	UINTN offset = 0;
	while (remaining > 0) {
		UINTN chunk = (remaining > (4U * 1024U * 1024U)) ? (4U * 1024U * 1024U) : remaining;
		st = xnup_file->Read(xnup_file, &chunk, payload + offset);
		if (EFI_ERROR(st) || chunk == 0) {
			err_msg = u"HakiOS: failed reading hakios.xnup\r\n";
			st = EFI_LOAD_ERROR;
			goto fail_free;
		}
		offset += chunk;
		remaining -= chunk;
		fb_progress(gop, offset, (UINTN)file_size, 0x00FFFFFFU);
	}
	xnup_file->Close(xnup_file);
	xnup_file = 0;

	size_t loader_off = 0;
	UINT32 loader_size = 0;
	if (!hakios_xnup_find_entry(payload, (size_t)file_size, "loader.efi", &loader_off, &loader_size) ||
	    loader_size < LOADER_MIN_SIZE) {
		err_msg = u"HakiOS: loader.efi missing from hakios.xnup\r\n";
		st = EFI_LOAD_ERROR;
		goto fail_free;
	}

	maybe_apply_cmdline_override(root, xnup_dir, payload);
	root->Close(root);
	root = 0;

	UINT8 *loader_buf = 0;
	st = bs->AllocatePool(EfiLoaderData, (UINTN)loader_size, (void **)&loader_buf);
	if (EFI_ERROR(st) || !loader_buf) {
		err_msg = u"HakiOS: failed to allocate loader buffer\r\n";
		goto fail_free;
	}

	hakios_mem_copy(loader_buf, payload + loader_off, (UINTN)loader_size);
	if (!hakios_pe_patch_payload_at(loader_buf, (size_t)loader_size, (uint64_t)payload_pa)) {
		bs->FreePool(loader_buf);
		err_msg = u"HakiOS: failed to patch loader.efi\r\n";
		st = EFI_LOAD_ERROR;
		goto fail_free;
	}

	EFI_HANDLE child = 0;
	st = bs->LoadImage(0, ImageHandle, 0, loader_buf, (UINTN)loader_size, &child);
	bs->FreePool(loader_buf);
	if (EFI_ERROR(st) || !child) {
		err_msg = u"HakiOS: LoadImage failed\r\n";
		goto fail_free;
	}

	fb_clear(gop, 0x00000000U);
	UINTN exit_sz = 0;
	CHAR16 *exit_data = 0;
	err_msg = u"HakiOS: loader.efi returned\r\n";
	st = bs->StartImage(child, &exit_sz, &exit_data);
	if (exit_data) {
		bs->FreePool(exit_data);
	}
	bs->UnloadImage(child);

fail_free:
	bs->FreePages(payload_pa, PAYLOAD_WINDOW_PAGES);
fail_close:
	if (xnup_file) {
		xnup_file->Close(xnup_file);
	}
	if (root) {
		root->Close(root);
	}
fail:
	con_print(SystemTable, err_msg);
	fb_progress(gop, 1, 1, 0x00FF3B30U);
	bs->Stall(3000000);
	if (had_rot && rot) {
		rot->SetRotation(rot, saved_rot);
	}
	return st;
}
