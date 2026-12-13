/* Standalone ARM64 UEFI launcher for HakiOS (rEFInd / Project Mu UEFI on Xiaomi Pad 5 nabu)
 *
 * Placed at: \EFI\HakiOS\hakios.efi
 * Companion payload: \EFI\HakiOS\hakios.xnup (contains loader.efi + XNU + APFS ramdisk + cmdline)
 * Optional boot-args override: \EFI\HakiOS\cmdline.txt
 */

typedef unsigned long long UINT64;
typedef unsigned int       UINT32;
typedef unsigned short     UINT16;
typedef unsigned char      UINT8;
typedef UINT16             CHAR16;
typedef UINT64             UINTN;
typedef UINT64             EFI_STATUS;
typedef UINT64             EFI_PHYSICAL_ADDRESS;
typedef void              *EFI_HANDLE;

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
    void *RaiseTPL;               /* 0x18 */
    void *RestoreTPL;             /* 0x20 */
    EFI_STATUS (*AllocatePages)(int Type, int MemoryType, UINTN Pages, EFI_PHYSICAL_ADDRESS *Memory); /* 0x28 */
    EFI_STATUS (*FreePages)(EFI_PHYSICAL_ADDRESS Memory, UINTN Pages);                                /* 0x30 */
    void *GetMemoryMap;           /* 0x38 */
    EFI_STATUS (*AllocatePool)(int PoolType, UINTN Size, void **Buffer);                              /* 0x40 */
    EFI_STATUS (*FreePool)(void *Buffer);                                                             /* 0x48 */
    void *CreateEvent;            /* 0x50 */
    void *SetTimer;               /* 0x58 */
    void *WaitForEvent;           /* 0x60 */
    void *SignalEvent;            /* 0x68 */
    void *CloseEvent;             /* 0x70 */
    void *CheckEvent;             /* 0x78 */
    void *InstallProtocolInterface;   /* 0x80 */
    void *ReinstallProtocolInterface; /* 0x88 */
    void *UninstallProtocolInterface; /* 0x90 */
    EFI_STATUS (*HandleProtocol)(EFI_HANDLE Handle, const EFI_GUID *Protocol, void **Interface);      /* 0x98 */
    void *Reserved;               /* 0xa0 */
    void *RegisterProtocolNotify; /* 0xa8 */
    void *LocateHandle;           /* 0xb0 */
    void *LocateDevicePath;       /* 0xb8 */
    void *InstallConfigurationTable; /* 0xc0 */
    EFI_STATUS (*LoadImage)(UINT8 BootPolicy, EFI_HANDLE ParentImageHandle, void *DevicePath,
                            void *SourceBuffer, UINTN SourceSize, EFI_HANDLE *ImageHandle);           /* 0xc8 */
    EFI_STATUS (*StartImage)(EFI_HANDLE ImageHandle, UINTN *ExitDataSize, CHAR16 **ExitData);         /* 0xd0 */
    void *Exit;                   /* 0xd8 */
    EFI_STATUS (*UnloadImage)(EFI_HANDLE ImageHandle);                                                /* 0xe0 */
    void *ExitBootServices;       /* 0xe8 */
    void *GetNextMonotonicCount;  /* 0xf0 */
    EFI_STATUS (*Stall)(UINTN Microseconds);                                                          /* 0xf8 */
    EFI_STATUS (*SetWatchdogTimer)(UINTN Timeout, UINT64 WatchdogCode, UINTN DataSize, CHAR16 *Data); /* 0x100 */
    void *ConnectController;      /* 0x108 */
    void *DisconnectController;   /* 0x110 */
    void *OpenProtocol;           /* 0x118 */
    void *CloseProtocol;          /* 0x120 */
    void *OpenProtocolInformation;/* 0x128 */
    void *ProtocolsPerHandle;     /* 0x130 */
    EFI_STATUS (*LocateHandleBuffer)(int SearchType, const EFI_GUID *Protocol, void *SearchKey,
                                     UINTN *NoHandles, EFI_HANDLE **Buffer);                          /* 0x138 */
    EFI_STATUS (*LocateProtocol)(const EFI_GUID *Protocol, void *Registration, void **Interface);     /* 0x140 */
} EFI_BOOT_SERVICES;

typedef struct {
    EFI_TABLE_HEADER                 Hdr;
    CHAR16                          *FirmwareVendor;       /* 0x18 */
    UINT32                           FirmwareRevision;     /* 0x20 */
    UINT32                           _Pad;                 /* 0x24 */
    EFI_HANDLE                       ConsoleInHandle;      /* 0x28 */
    void                            *ConIn;                /* 0x30 */
    EFI_HANDLE                       ConsoleOutHandle;     /* 0x38 */
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut;               /* 0x40 */
    EFI_HANDLE                       StandardErrorHandle;  /* 0x48 */
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *StdErr;               /* 0x50 */
    void                            *RuntimeServices;      /* 0x58 */
    EFI_BOOT_SERVICES               *BootServices;         /* 0x60 */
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
    { 0x0964E5B22, 0x6459, 0x11D2, { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B } };
static const EFI_GUID kFileInfoGuid =
    { 0x09576E92, 0x6D3F, 0x11D2, { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B } };
static const EFI_GUID kGopGuid =
    { 0x9042A9DE, 0x23DC, 0x4A38, { 0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A } };
static const EFI_GUID kGopRotateGuid =
    { 0xDA62085C, 0x96E4, 0x4345, { 0xA3, 0xB0, 0x98, 0x89, 0xDA, 0xF3, 0x16, 0xB7 } };

EFI_STATUS efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable);
/* Ensure a non-empty .reloc directory so all EDK2 PeCoffLib builds can rebase freely */
__attribute__((used)) static void *volatile kRelocAnchor = (void *)&efi_main;

#define PAYLOAD_WINDOW_PAGES   0x4000ULL       /* 64 MiB */
#define PAYLOAD_WINDOW_BYTES   (PAYLOAD_WINDOW_PAGES * 4096ULL)
#define PREFERRED_PAYLOAD_PA   0xa4000000ULL
#define XNUP_MAGIC             0x50554e58U     /* 'XNUP' */
#define LOADER_OFFSET_IN_XNUP  0x20ULL
#define LOADER_MIN_SIZE        16384ULL

static void mem_zero(void *dst, UINTN n) {
    volatile UINT8 *p = (volatile UINT8 *)dst;
    while (n >= 8) {
        *(volatile UINT64 *)p = 0;
        p += 8;
        n -= 8;
    }
    while (n--) *p++ = 0;
}

static void mem_copy(void *dst, const void *src, UINTN n) {
    UINT8 *d = (UINT8 *)dst;
    const UINT8 *s = (const UINT8 *)src;
    while (n >= 8) {
        *(UINT64 *)d = *(const UINT64 *)s;
        d += 8;
        s += 8;
        n -= 8;
    }
    while (n--) *d++ = *s++;
}

static int str_eq16(const UINT8 *name16, const char *lit) {
    for (UINTN i = 0; i < 16; i++) {
        UINT8 c = (UINT8)lit[i];
        if (name16[i] != c) return 0;
        if (c == 0) return 1;
    }
    return lit[16] == 0;
}

static void fb_clear(EFI_GRAPHICS_OUTPUT_PROTOCOL *gop, UINT32 color) {
    if (!gop || !gop->Mode || !gop->Mode->Info || !gop->Mode->FrameBufferBase) return;
    UINT32 *fb = (UINT32 *)(UINTN)gop->Mode->FrameBufferBase;
    UINTN count = (UINTN)gop->Mode->Info->PixelsPerScanLine * (UINTN)gop->Mode->Info->VerticalResolution;
    for (UINTN i = 0; i < count; i++) fb[i] = color;
}

static void fb_progress(EFI_GRAPHICS_OUTPUT_PROTOCOL *gop, UINTN done, UINTN total, UINT32 fg) {
    if (!gop || !gop->Mode || !gop->Mode->Info || !gop->Mode->FrameBufferBase || total == 0) return;
    UINT32 w = gop->Mode->Info->HorizontalResolution;
    UINT32 h = gop->Mode->Info->VerticalResolution;
    UINT32 stride = gop->Mode->Info->PixelsPerScanLine;
    if (w < 200 || h < 200) return;
    UINT32 bar_w = w / 2;
    UINT32 bar_h = 8;
    UINT32 x0 = (w - bar_w) / 2;
    UINT32 y0 = (h * 3) / 4;
    UINT32 filled = (UINT32)((done * (UINTN)bar_w) / total);
    if (filled > bar_w) filled = bar_w;
    UINT32 *fb = (UINT32 *)(UINTN)gop->Mode->FrameBufferBase;
    for (UINT32 y = 0; y < bar_h; y++) {
        UINT32 *row = fb + (UINTN)(y0 + y) * stride + x0;
        for (UINT32 x = 0; x < bar_w; x++) {
            row[x] = (x < filled) ? fg : 0x00222222U;
        }
    }
}

static UINT32 calc_pe_checksum(const UINT8 *buf, UINTN len, UINTN chk_off) {
    UINT64 sum = 0;
    for (UINTN i = 0; i < len; i += 2) {
        if (i == chk_off || i == chk_off + 2) continue;
        UINT16 word = (UINT16)buf[i] | ((i + 1 < len) ? ((UINT16)buf[i + 1] << 8) : 0);
        sum += word;
        sum = (sum & 0xffffULL) + (sum >> 16);
    }
    sum = (sum & 0xffffULL) + (sum >> 16);
    return (UINT32)(sum + len);
}

static EFI_STATUS allocate_payload_window(EFI_BOOT_SERVICES *bs, EFI_PHYSICAL_ADDRESS *out_pa) {
    EFI_PHYSICAL_ADDRESS pa = PREFERRED_PAYLOAD_PA;
    EFI_STATUS st = bs->AllocatePages(AllocateAddress, EfiLoaderData, PAYLOAD_WINDOW_PAGES, &pa);
    if (!EFI_ERROR(st)) {
        *out_pa = pa;
        return EFI_SUCCESS;
    }
    /* Fallback: allocate 16 KiB-aligned 64 MiB window below 0xf0000000 */
    UINTN extra = 4;
    pa = 0xefffffffULL;
    st = bs->AllocatePages(AllocateMaxAddress, EfiLoaderData, PAYLOAD_WINDOW_PAGES + extra, &pa);
    if (EFI_ERROR(st)) {
        st = bs->AllocatePages(AllocateAnyPages, EfiLoaderData, PAYLOAD_WINDOW_PAGES + extra, &pa);
        if (EFI_ERROR(st)) return st;
    }
    EFI_PHYSICAL_ADDRESS aligned = (pa + 0x3fffULL) & ~0x3fffULL;
    UINTN lead_pages = (UINTN)((aligned - pa) >> 12);
    UINTN tail_pages = extra - lead_pages;
    if (lead_pages) bs->FreePages(pa, lead_pages);
    if (tail_pages) bs->FreePages(aligned + PAYLOAD_WINDOW_BYTES, tail_pages);
    *out_pa = aligned;
    return EFI_SUCCESS;
}

static EFI_STATUS open_esp_root(EFI_HANDLE image_handle, EFI_BOOT_SERVICES *bs,
                                EFI_FILE_PROTOCOL **out_root, EFI_FILE_PROTOCOL **out_xnup) {
    static const CHAR16 kXnupPath[] = L"\\EFI\\HakiOS\\hakios.xnup";
    EFI_LOADED_IMAGE_PROTOCOL *li = 0;
    if (!EFI_ERROR(bs->HandleProtocol(image_handle, &kLoadedImageGuid, (void **)&li)) && li && li->DeviceHandle) {
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = 0;
        if (!EFI_ERROR(bs->HandleProtocol(li->DeviceHandle, &kSimpleFsGuid, (void **)&fs)) && fs) {
            EFI_FILE_PROTOCOL *root = 0, *file = 0;
            if (!EFI_ERROR(fs->OpenVolume(fs, &root)) && root) {
                if (!EFI_ERROR(root->Open(root, &file, kXnupPath, EFI_FILE_MODE_READ, 0)) && file) {
                    *out_root = root;
                    *out_xnup = file;
                    return EFI_SUCCESS;
                }
                root->Close(root);
            }
        }
    }
    /* Fallback: scan all SimpleFileSystem handles */
    UINTN count = 0;
    EFI_HANDLE *handles = 0;
    EFI_STATUS st = bs->LocateHandleBuffer(2 /* ByProtocol */, &kSimpleFsGuid, 0, &count, &handles);
    if (EFI_ERROR(st) || !handles) return EFI_NOT_FOUND;
    for (UINTN i = 0; i < count; i++) {
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = 0;
        if (EFI_ERROR(bs->HandleProtocol(handles[i], &kSimpleFsGuid, (void **)&fs)) || !fs) continue;
        EFI_FILE_PROTOCOL *root = 0, *file = 0;
        if (EFI_ERROR(fs->OpenVolume(fs, &root)) || !root) continue;
        if (!EFI_ERROR(root->Open(root, &file, kXnupPath, EFI_FILE_MODE_READ, 0)) && file) {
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

static UINT64 get_file_size(EFI_FILE_PROTOCOL *file) {
    UINT8 info_buf[256];
    UINTN info_sz = sizeof(info_buf);
    if (!EFI_ERROR(file->GetInfo(file, &kFileInfoGuid, &info_sz, info_buf)) && info_sz >= 16) {
        return *(UINT64 *)(info_buf + 8);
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

static void maybe_apply_cmdline_override(EFI_FILE_PROTOCOL *root, UINT8 *xnup, UINTN xnup_total) {
    static const CHAR16 kCmdPath[] = L"\\EFI\\HakiOS\\cmdline.txt";
    EFI_FILE_PROTOCOL *cf = 0;
    if (EFI_ERROR(root->Open(root, &cf, kCmdPath, EFI_FILE_MODE_READ, 0)) || !cf) return;
    UINT8 buf[1024];
    mem_zero(buf, sizeof(buf));
    UINTN rd = sizeof(buf) - 1;
    EFI_STATUS st = cf->Read(cf, &rd, buf);
    cf->Close(cf);
    if (EFI_ERROR(st) || rd == 0) return;
    while (rd > 0 && (buf[rd - 1] == '\n' || buf[rd - 1] == '\r' || buf[rd - 1] == ' ' || buf[rd - 1] == 0))
        rd--;
    if (rd == 0) return;

    UINTN pos = 8;
    UINTN limit = 8 + xnup_total;
    while (pos + 24 <= limit) {
        const UINT8 *ename = xnup + pos;
        if (ename[0] == 0) break;
        UINT64 esz = *(UINT64 *)(xnup + pos + 16);
        UINTN data_off = pos + 24;
        if (data_off + esz > limit) break;
        if (str_eq16(ename, "cmdline") && esz >= 64ULL && esz <= sizeof(buf) && rd < esz) {
            mem_zero(xnup + data_off, (UINTN)esz);
            mem_copy(xnup + data_off, buf, rd);
            break;
        }
        UINTN aligned = (UINTN)((esz + 15ULL) & ~15ULL);
        pos = data_off + aligned;
    }
}

EFI_STATUS efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    EFI_BOOT_SERVICES *bs = SystemTable->BootServices;
    bs->SetWatchdogTimer(0, 0, 0, 0);

    /* Reset rEFInd's GopRotate (if loaded) back to native 0-degree orientation */
    GOP_ROTATE_PROTOCOL *rot = 0;
    UINT32 saved_rot = 0;
    int had_rot = 0;
    if (!EFI_ERROR(bs->LocateProtocol(&kGopRotateGuid, 0, (void **)&rot)) && rot) {
        if (!EFI_ERROR(rot->GetRotation(rot, &saved_rot))) had_rot = 1;
        rot->SetRotation(rot, 0);
    }

    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = 0;
    bs->LocateProtocol(&kGopGuid, 0, (void **)&gop);
    fb_clear(gop, 0x00000000U);

    EFI_FILE_PROTOCOL *root = 0, *xnup_file = 0;
    EFI_STATUS st = open_esp_root(ImageHandle, bs, &root, &xnup_file);
    if (EFI_ERROR(st)) goto fail;

    UINT64 file_size = get_file_size(xnup_file);
    if (file_size < LOADER_OFFSET_IN_XNUP + LOADER_MIN_SIZE || file_size > PAYLOAD_WINDOW_BYTES) {
        st = EFI_LOAD_ERROR;
        goto fail_close;
    }

    EFI_PHYSICAL_ADDRESS payload_pa = 0;
    st = allocate_payload_window(bs, &payload_pa);
    if (EFI_ERROR(st)) goto fail_close;

    UINT8 *payload = (UINT8 *)(UINTN)payload_pa;
    mem_zero(payload, PAYLOAD_WINDOW_BYTES);

    /* Read hakios.xnup in 4 MiB chunks with progress bar */
    UINTN remaining = (UINTN)file_size;
    UINTN offset = 0;
    while (remaining > 0) {
        UINTN chunk = (remaining > (4U * 1024U * 1024U)) ? (4U * 1024U * 1024U) : remaining;
        st = xnup_file->Read(xnup_file, &chunk, payload + offset);
        if (EFI_ERROR(st) || chunk == 0) {
            st = EFI_LOAD_ERROR;
            goto fail_free;
        }
        offset += chunk;
        remaining -= chunk;
        fb_progress(gop, offset, (UINTN)file_size, 0x00FFFFFFU);
    }
    xnup_file->Close(xnup_file);
    xnup_file = 0;

    /* Validate XNUP header and embedded loader.efi */
    UINT32 magic = *(UINT32 *)payload;
    UINT32 xnup_total = *(UINT32 *)(payload + 4);
    UINT64 loader_size = *(UINT64 *)(payload + 24);
    if (magic != XNUP_MAGIC || (UINT64)xnup_total + 8ULL > file_size ||
        !str_eq16(payload + 8, "loader.efi") ||
        loader_size < 4096ULL || loader_size > (UINT64)xnup_total - 24ULL) {
        st = EFI_LOAD_ERROR;
        goto fail_free;
    }

    maybe_apply_cmdline_override(root, payload, xnup_total);
    root->Close(root);
    root = 0;

    /* Stage loader.efi and dynamically patch payload_base (.data + 0) and PE CheckSum */
    UINT8 *loader_buf = 0;
    st = bs->AllocatePool(EfiLoaderData, (UINTN)loader_size, (void **)&loader_buf);
    if (EFI_ERROR(st) || !loader_buf) goto fail_free;

    mem_copy(loader_buf, payload + LOADER_OFFSET_IN_XNUP, (UINTN)loader_size);
    if (loader_buf[0] != 'M' || loader_buf[1] != 'Z') {
        bs->FreePool(loader_buf);
        st = EFI_LOAD_ERROR;
        goto fail_free;
    }

    UINT32 pe_off = *(UINT32 *)(loader_buf + 0x3c);
    UINT32 chksum_off = pe_off + 24U + 64U;
    UINT32 ptr_off = 0;
    if (pe_off + 24U + 240U < loader_size &&
        loader_buf[pe_off] == 'P' && loader_buf[pe_off + 1] == 'E') {
        UINT16 nsec = *(UINT16 *)(loader_buf + pe_off + 6);
        UINT16 opt_sz = *(UINT16 *)(loader_buf + pe_off + 20);
        UINT32 sec_off = pe_off + 24U + (UINT32)opt_sz;
        for (UINT16 si = 0; si < nsec && sec_off + 40U <= loader_size; si++, sec_off += 40U) {
            if (loader_buf[sec_off + 0] == '.' && loader_buf[sec_off + 1] == 'd' &&
                loader_buf[sec_off + 2] == 'a' && loader_buf[sec_off + 3] == 't' &&
                loader_buf[sec_off + 4] == 'a' && loader_buf[sec_off + 5] == 0) {
                ptr_off = *(UINT32 *)(loader_buf + sec_off + 20);
                break;
            }
        }
    }
    if (ptr_off == 0 || (UINT64)ptr_off + 8ULL > loader_size ||
        *(UINT64 *)(loader_buf + ptr_off) != 0xf0000000ULL) {
        bs->FreePool(loader_buf);
        st = EFI_LOAD_ERROR;
        goto fail_free;
    }

    *(UINT64 *)(loader_buf + ptr_off) = (UINT64)payload_pa;
    *(UINT32 *)(loader_buf + chksum_off) = 0;
    *(UINT32 *)(loader_buf + chksum_off) =
        calc_pe_checksum(loader_buf, (UINTN)loader_size, chksum_off);

    EFI_HANDLE child = 0;
    st = bs->LoadImage(0, ImageHandle, 0, loader_buf, (UINTN)loader_size, &child);
    bs->FreePool(loader_buf);
    if (EFI_ERROR(st) || !child) goto fail_free;

    fb_clear(gop, 0x00000000U);
    UINTN exit_sz = 0;
    CHAR16 *exit_data = 0;
    st = bs->StartImage(child, &exit_sz, &exit_data);
    bs->UnloadImage(child);

fail_free:
    bs->FreePages(payload_pa, PAYLOAD_WINDOW_PAGES);
fail_close:
    if (xnup_file) xnup_file->Close(xnup_file);
    if (root) root->Close(root);
fail:
    /* Indicate error with red bar briefly, restore rotation, and return cleanly to rEFInd */
    fb_progress(gop, 1, 1, 0x00FF3B30U);
    bs->Stall(3000000);
    if (had_rot && rot) rot->SetRotation(rot, saved_rot);
    return st;
}
