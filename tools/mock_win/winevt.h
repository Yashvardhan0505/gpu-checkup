#pragma once
#include "windows.h"
typedef HANDLE EVT_HANDLE;
typedef EVT_HANDLE* PEVT_HANDLE;
typedef enum _EVT_QUERY_FLAGS {
  EvtQueryChannelPath = 0x1,
  EvtQueryFilePath = 0x2,
  EvtQueryForwardDirection = 0x100,
  EvtQueryReverseDirection = 0x200,
  EvtQueryTolerateQueryErrors = 0x1000
} EVT_QUERY_FLAGS;
typedef enum _EVT_RENDER_FLAGS { EvtRenderEventValues = 0, EvtRenderEventXml = 1, EvtRenderBookmark = 2 } EVT_RENDER_FLAGS;
extern "C" {
EVT_HANDLE EvtQuery(EVT_HANDLE Session, LPCWSTR Path, LPCWSTR Query, DWORD Flags);
BOOL EvtNext(EVT_HANDLE ResultSet, DWORD EventsSize, PEVT_HANDLE Events, DWORD Timeout, DWORD Flags, PDWORD Returned);
BOOL EvtRender(EVT_HANDLE Context, EVT_HANDLE Fragment, DWORD Flags, DWORD BufferSize, PVOID Buffer, PDWORD BufferUsed,
               PDWORD PropertyCount);
BOOL EvtClose(EVT_HANDLE Object);
}
