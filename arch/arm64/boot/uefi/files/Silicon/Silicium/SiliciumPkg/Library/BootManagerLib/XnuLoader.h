#ifndef _XNU_LOADER_H_
#define _XNU_LOADER_H_

#define XNU_PAYLOAD_BASE      0xF0000000ULL
#define XNU_PAYLOAD_MAX_SIZE  0x04000000ULL
#define XNU_PAYLOAD_MAGIC     0x50554E58

typedef struct {
  UINT32 Magic;
  UINT32 Size;
} XNU_PAYLOAD_HEADER;

typedef struct {
  CHAR8  Name[16];
  UINT32 Size;
  UINT32 Reserved;
} XNU_PAYLOAD_ENTRY;

#define XNU_LOG_PARTITION  L"logdump"

#define XNU_MARKER_MAGIC  0x584E5521

BOOLEAN
XnuPayloadPresent ();

VOID
XnuLoaderMain ();

#endif
