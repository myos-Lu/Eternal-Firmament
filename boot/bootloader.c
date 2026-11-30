typedef unsigned short wchar_t;
typedef unsigned long long uint64_t;
typedef unsigned int uint32_t;
typedef unsigned short uint16_t;
typedef unsigned char uint8_t;
typedef void *EFI_HANDLE;

typedef uint64_t EFI_STATUS;
typedef uint64_t UINTN;

#define EFI_SUCCESS 0

typedef struct {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
} EFI_GUID;

#define EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID \
    {0x0964e5b22,0x6459,0x11d2,{0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}}
#define EFI_FILE_INFO_ID \
    {0x09576e92,0x6d3f,0x11d2,{0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}}

typedef struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;
typedef EFI_STATUS (__attribute__((ms_abi)) *EFI_TEXT_OUTPUT_STRING)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, wchar_t *String);
typedef EFI_STATUS (__attribute__((ms_abi)) *EFI_TEXT_CLEAR_SCREEN)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This);

struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
    void *Reset;
    EFI_TEXT_OUTPUT_STRING OutputString;
    void *TestString;
    void *QueryMode;
    void *SetMode;
    void *SetAttribute;
    EFI_TEXT_CLEAR_SCREEN ClearScreen;
    void *SetCursorPosition;
    void *EnableCursor;
    void *Mode;
};

typedef struct _EFI_FILE_PROTOCOL EFI_FILE_PROTOCOL;
typedef EFI_STATUS (__attribute__((ms_abi)) *EFI_FILE_OPEN)(EFI_FILE_PROTOCOL *This, EFI_FILE_PROTOCOL **NewHandle, wchar_t *FileName, uint64_t OpenMode, uint64_t Attributes);
typedef EFI_STATUS (__attribute__((ms_abi)) *EFI_FILE_CLOSE)(EFI_FILE_PROTOCOL *This);
typedef EFI_STATUS (__attribute__((ms_abi)) *EFI_FILE_READ)(EFI_FILE_PROTOCOL *This, uint64_t *BufferSize, void *Buffer);
typedef EFI_STATUS (__attribute__((ms_abi)) *EFI_FILE_GET_INFO)(EFI_FILE_PROTOCOL *This, EFI_GUID *InformationType, uint64_t *BufferSize, void *Buffer);

struct _EFI_FILE_PROTOCOL {
    uint64_t Revision;
    EFI_FILE_OPEN Open;
    EFI_FILE_CLOSE Close;
    void *Delete;
    EFI_FILE_READ Read;
    void *Write;
    void *GetPosition;
    void *SetPosition;
    EFI_FILE_GET_INFO GetInfo;
    void *Flush;
};

typedef struct {
    uint64_t Revision;
    void *OpenVolume;
} EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;
typedef EFI_STATUS (__attribute__((ms_abi)) *EFI_SIMPLE_FILE_SYSTEM_OPEN_VOLUME)(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *This, EFI_FILE_PROTOCOL **Root);

typedef struct {
    unsigned char Hdr[24];
    wchar_t *FirmwareVendor;
    uint32_t FirmwareRevision;
    uint32_t pad;
    EFI_HANDLE ConsoleInHandle;
    void *ConIn;
    EFI_HANDLE ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut;
    EFI_HANDLE StandardErrorHandle;
    void *StdErr;
    void *RuntimeServices;
    void *BootServices;
} EFI_SYSTEM_TABLE;

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr;


typedef struct {
    uint32_t MaxMode;
    uint32_t Mode;
    struct EFI_GOP_MODE_INFO_S *Info;
    uint32_t SizeOfInfo;
    uint64_t FrameBufferBase;
    uint64_t FrameBufferSize;
} EFI_GOP_MODE;

struct EFI_GOP_S;
typedef EFI_STATUS (__attribute__((ms_abi)) *EFI_GOP_SET_MODE)(struct EFI_GOP_S *This, uint32_t ModeNumber);
typedef EFI_STATUS (__attribute__((ms_abi)) *EFI_GOP_QUERY_MODE)(struct EFI_GOP_S *This, uint32_t ModeNumber, struct EFI_GOP_MODE_INFO_S **Info, uint64_t SizeOfInfo);

typedef struct EFI_GOP_S {
    EFI_GOP_QUERY_MODE QueryMode;
    EFI_GOP_SET_MODE SetMode;
    void *Blt;
    EFI_GOP_MODE *Mode;
} EFI_GOP;

typedef struct EFI_GOP_MODE_INFO_S {
    uint32_t Version;
    uint32_t HorizontalResolution;
    uint32_t VerticalResolution;
    uint32_t PixelFormat;
    uint8_t  PixelInformation[16];
    uint32_t PixelsPerScanLine;
} EFI_GOP_MODE_INFO;

typedef struct {
    uint32_t magic;
    uint32_t version;
    void *system_table;
    void *mmap;
    uint64_t mmap_size;
    uint64_t desc_size;
    void *fb_addr;
    uint32_t fb_width;
    uint32_t fb_height;
    uint32_t fb_scanline_bytes;
    uint32_t fb_pixel_format;
    void *acpi_rsdp;
    const char *cmdline;
} BOOT_INFO;

#define BOOT_INFO_MAGIC 0x544F4F42u

#define PT_LOAD 1

typedef EFI_STATUS (__attribute__((ms_abi)) *EFI_LOCATE_PROTOCOL)(EFI_GUID *, void *, void **);
typedef EFI_STATUS (__attribute__((ms_abi)) *EFI_ALLOCATE_POOL)(uint64_t, UINTN, void **);

void print(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut, wchar_t *s) {
    if (ConOut) ConOut->OutputString(ConOut, s);
}

EFI_STATUS load_kernel(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *ST) {
    void *BS = ST->BootServices;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut = ST->ConOut;

    EFI_LOCATE_PROTOCOL LocateProtocol = *(EFI_LOCATE_PROTOCOL*)((uint8_t*)BS + 0x140);
    EFI_ALLOCATE_POOL AllocatePool = *(EFI_ALLOCATE_POOL*)((uint8_t*)BS + 0x40);

    EFI_GUID fsGuid = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = 0;
    EFI_STATUS status = LocateProtocol(&fsGuid, 0, (void**)&fs);
    if (status) { print(ConOut, L"FS protocol not found\r\n"); return status; }

    EFI_SIMPLE_FILE_SYSTEM_OPEN_VOLUME OpenVolume = (EFI_SIMPLE_FILE_SYSTEM_OPEN_VOLUME)fs->OpenVolume;
    EFI_FILE_PROTOCOL *root = 0;
    status = OpenVolume(fs, &root);
    if (status) { print(ConOut, L"Open volume failed\r\n"); return status; }

    EFI_FILE_PROTOCOL *file = 0;
    status = root->Open(root, &file, L"kernel.elf", 1, 0);
    if (status) { print(ConOut, L"kernel.elf not found\r\n"); root->Close(root); return status; }

    EFI_GUID infoGuid = EFI_FILE_INFO_ID;
    uint8_t infoBuf[256];
    uint64_t infoSize = sizeof(infoBuf);
    status = file->GetInfo(file, &infoGuid, &infoSize, infoBuf);
    if (status) { print(ConOut, L"GetInfo failed\r\n"); file->Close(file); root->Close(root); return status; }
    uint64_t fileSize = ((uint64_t*)infoBuf)[1];

    void *kernelBuf = 0;
    status = AllocatePool(0, fileSize, &kernelBuf);
    if (status) { print(ConOut, L"Alloc failed\r\n"); file->Close(file); root->Close(root); return status; }
    uint64_t readSize = fileSize;
    status = file->Read(file, &readSize, kernelBuf);
    if (status || readSize != fileSize) { print(ConOut, L"Read failed\r\n"); file->Close(file); root->Close(root); return status; }
    file->Close(file);
    root->Close(root);

    Elf64_Ehdr *ehdr = (Elf64_Ehdr*)kernelBuf;
    if (ehdr->e_ident[0] != 0x7f || ehdr->e_ident[1] != 'E' ||
        ehdr->e_ident[2] != 'L' || ehdr->e_ident[3] != 'F' ||
        ehdr->e_type != 2 || ehdr->e_machine != 0x3E) {
        print(ConOut, L"Invalid ELF\r\n"); return 1;
    }

    Elf64_Phdr *phdrs = (Elf64_Phdr*)((uint8_t*)kernelBuf + ehdr->e_phoff);
    for (int i = 0; i < ehdr->e_phnum; i++) {
        if (phdrs[i].p_type != PT_LOAD) continue;
        uint8_t *dest = (uint8_t*)phdrs[i].p_vaddr;
        uint64_t filesz = phdrs[i].p_filesz;
        uint64_t memsz = phdrs[i].p_memsz;
        uint8_t *src = (uint8_t*)kernelBuf + phdrs[i].p_offset;
        for (uint64_t j = 0; j < filesz; j++) dest[j] = src[j];
        for (uint64_t j = filesz; j < memsz; j++) dest[j] = 0;
    }

    BOOT_INFO *bi = (BOOT_INFO *)(uint64_t)0x10000;
    for (uint64_t i = 0; i < sizeof(BOOT_INFO); i++) ((uint8_t *)bi)[i] = 0;
    bi->magic = BOOT_INFO_MAGIC;
    bi->version = 1;
    bi->system_table = ST;

    EFI_GUID gopGuid = {0x9042a9de,0x23dc,0x4a38,{0x96,0xfb,0x7a,0xde,0xd0,0x80,0x51,0x6a}};
    EFI_GOP *gop = 0;
    if (LocateProtocol(&gopGuid, 0, (void **)&gop) == 0 && gop && gop->Mode && gop->Mode->Info) {
        uint32_t best = 0;
        unsigned int best_area = 0;
        for (uint32_t mi = 0; mi < gop->Mode->MaxMode; mi++) {
            struct EFI_GOP_MODE_INFO_S *inf = 0;
            if (gop->QueryMode(gop, mi, &inf, gop->Mode->SizeOfInfo) != 0 || !inf) continue;
            unsigned int w = inf->HorizontalResolution, h = inf->VerticalResolution;
            if (w >= 800 && w <= 1366 && h >= 600 && h <= 768 && w * h > best_area) {
                best_area = w * h;
                best = mi;
            }
        }
        if (best_area) gop->SetMode(gop, best);
        bi->fb_addr = (void *)(uint64_t)gop->Mode->FrameBufferBase;
        bi->fb_width = gop->Mode->Info->HorizontalResolution;
        bi->fb_height = gop->Mode->Info->VerticalResolution;
        bi->fb_scanline_bytes = gop->Mode->Info->PixelsPerScanLine * 4;
        bi->fb_pixel_format = gop->Mode->Info->PixelFormat;
        print(ConOut, L"GOP framebuffer captured\r\n");
    }

    void (__attribute__((ms_abi)) *kernel_entry)(EFI_SYSTEM_TABLE*, BOOT_INFO*) = (void (__attribute__((ms_abi)) *)(EFI_SYSTEM_TABLE*, BOOT_INFO*))ehdr->e_entry;
    print(ConOut, L"Jumping to kernel...\r\n");
    kernel_entry(ST, bi);

    return EFI_SUCCESS;
}

__attribute__((ms_abi)) uint64_t efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    SystemTable->ConOut->ClearScreen(SystemTable->ConOut);
    print(SystemTable->ConOut, L"Eternal Firmament OS\r\n");
    load_kernel(ImageHandle, SystemTable);
    return EFI_SUCCESS;
}
