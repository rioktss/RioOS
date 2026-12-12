/*
 * MIT License
 *
 * Copyright (c) 2026 Rio okta kusuma
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files, to deal in the Software
 * without restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies of the
 * Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */


#ifndef RIOS_UEFI_EFI_H
#define RIOS_UEFI_EFI_H

/* The few UEFI definitions the RioOS loader needs (UEFI 2.x, AArch64). Written out here so that building rioos.iso needs
   nothing but clang and lld (no gnu-efi / EDK II headers). */

typedef unsigned char       u8;
typedef unsigned short      u16;
typedef unsigned int        u32;
typedef unsigned long long  u64;
typedef u64                 UINTN;
typedef u64                 EFI_STATUS;
typedef void*               EFI_HANDLE;
typedef u16                 CHAR16;
typedef u64                 EFI_PHYSICAL_ADDRESS;

#define EFI_SUCCESS             0ULL
#define EFI_ERR                 0x8000000000000000ULL
#define EFI_BUFFER_TOO_SMALL    (EFI_ERR | 5ULL)
#define EFI_INVALID_PARAMETER   (EFI_ERR | 2ULL)
#define EFI_NOT_FOUND           (EFI_ERR | 14ULL)
#define EFI_LOAD_ERROR          (EFI_ERR | 1ULL)
#define EFI_UNSUPPORTED         (EFI_ERR | 3ULL)
#define EFI_ABORTED             (EFI_ERR | 21ULL)

typedef struct { u32 a; u16 b; u16 c; u8 d[8]; } EFI_GUID;

typedef struct { u64 Signature; u32 Revision; u32 HeaderSize; u32 CRC32; u32 Reserved; } EFI_TABLE_HEADER;

struct EFI_SIMPLE_TEXT_OUTPUT;
typedef EFI_STATUS (*EFI_TEXT_STRING)(struct EFI_SIMPLE_TEXT_OUTPUT* This, const CHAR16* String);
typedef struct EFI_SIMPLE_TEXT_OUTPUT
{
    void* Reset;
    EFI_TEXT_STRING OutputString;
    void* TestString;
    void* QueryMode;
    void* SetMode;
    void* SetAttribute;
    void* ClearScreen;
    void* SetCursorPosition;
    void* EnableCursor;
    void* Mode;
} EFI_SIMPLE_TEXT_OUTPUT;

typedef struct
{
    u32 Type; u32 Pad;
    EFI_PHYSICAL_ADDRESS PhysicalStart;
    u64 VirtualStart;
    u64 NumberOfPages;
    u64 Attribute;
} EFI_MEMORY_DESCRIPTOR;

#define AllocateAnyPages   0
#define AllocateMaxAddress 1
#define AllocateAddress    2

#define EfiLoaderCode          1
#define EfiLoaderData          2
#define EfiBootServicesCode    3
#define EfiBootServicesData    4
#define EfiRuntimeServicesCode 5
#define EfiRuntimeServicesData 6
#define EfiConventionalMemory  7

typedef struct EFI_BOOT_SERVICES
{
    EFI_TABLE_HEADER Hdr;
    void* RaiseTPL;
    void* RestoreTPL;
    EFI_STATUS (*AllocatePages)(u32 Type, u32 MemoryType, UINTN Pages, EFI_PHYSICAL_ADDRESS* Memory);
    EFI_STATUS (*FreePages)(EFI_PHYSICAL_ADDRESS Memory, UINTN Pages);
    EFI_STATUS (*GetMemoryMap)(UINTN* MemoryMapSize, EFI_MEMORY_DESCRIPTOR* MemoryMap, UINTN* MapKey, UINTN* DescriptorSize, u32* DescriptorVersion);
    EFI_STATUS (*AllocatePool)(u32 PoolType, UINTN Size, void** Buffer);
    EFI_STATUS (*FreePool)(void* Buffer);
    void* CreateEvent;
    void* SetTimer;
    void* WaitForEvent;
    void* SignalEvent;
    void* CloseEvent;
    void* CheckEvent;
    void* InstallProtocolInterface;
    void* ReinstallProtocolInterface;
    void* UninstallProtocolInterface;
    EFI_STATUS (*HandleProtocol)(EFI_HANDLE Handle, const EFI_GUID* Protocol, void** Interface);
    void* Reserved;
    void* RegisterProtocolNotify;
    void* LocateHandle;
    void* LocateDevicePath;
    void* InstallConfigurationTable;
    void* LoadImage;
    void* StartImage;
    void* Exit;
    void* UnloadImage;
    EFI_STATUS (*ExitBootServices)(EFI_HANDLE ImageHandle, UINTN MapKey);
    void* GetNextMonotonicCount;
    EFI_STATUS (*Stall)(UINTN Microseconds);
    EFI_STATUS (*SetWatchdogTimer)(UINTN Timeout, u64 WatchdogCode, UINTN DataSize, CHAR16* WatchdogData);
} EFI_BOOT_SERVICES;

typedef struct { EFI_GUID VendorGuid; void* VendorTable; } EFI_CONFIGURATION_TABLE;

typedef struct EFI_SYSTEM_TABLE
{
    EFI_TABLE_HEADER Hdr;
    CHAR16* FirmwareVendor;
    u32 FirmwareRevision;
    EFI_HANDLE ConsoleInHandle;
    void* ConIn;
    EFI_HANDLE ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT* ConOut;
    EFI_HANDLE StandardErrorHandle;
    EFI_SIMPLE_TEXT_OUTPUT* StdErr;
    void* RuntimeServices;
    EFI_BOOT_SERVICES* BootServices;
    UINTN NumberOfTableEntries;
    EFI_CONFIGURATION_TABLE* ConfigurationTable;
} EFI_SYSTEM_TABLE;

typedef struct
{
    u32 Revision;
    EFI_HANDLE ParentHandle;
    EFI_SYSTEM_TABLE* SystemTable;
    EFI_HANDLE DeviceHandle;
    void* FilePath;
    void* Reserved;
    u32 LoadOptionsSize;
    void* LoadOptions;
    void* ImageBase;
    u64 ImageSize;
} EFI_LOADED_IMAGE_PROTOCOL;

struct EFI_FILE_PROTOCOL;
typedef struct EFI_FILE_PROTOCOL
{
    u64 Revision;
    EFI_STATUS (*Open)(struct EFI_FILE_PROTOCOL* This, struct EFI_FILE_PROTOCOL** NewHandle, const CHAR16* FileName, u64 OpenMode, u64 Attributes);
    EFI_STATUS (*Close)(struct EFI_FILE_PROTOCOL* This);
    void* Delete;
    EFI_STATUS (*Read)(struct EFI_FILE_PROTOCOL* This, UINTN* BufferSize, void* Buffer);
    void* Write;
    EFI_STATUS (*GetPosition)(struct EFI_FILE_PROTOCOL* This, u64* Position);
    EFI_STATUS (*SetPosition)(struct EFI_FILE_PROTOCOL* This, u64 Position);
} EFI_FILE_PROTOCOL;

typedef struct EFI_SIMPLE_FILE_SYSTEM_PROTOCOL
{
    u64 Revision;
    EFI_STATUS (*OpenVolume)(struct EFI_SIMPLE_FILE_SYSTEM_PROTOCOL* This, EFI_FILE_PROTOCOL** Root);
} EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;

#define EFI_FILE_MODE_READ 1ULL

#endif
